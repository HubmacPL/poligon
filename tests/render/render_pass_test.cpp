// Checks a game's render passes (docs/en/shaders.md, Level 3), built by poligon_shader_tool at
// build time (shaders/pass_*.pass.hlsl): a full-screen pass at each of the seven points, reading
// the scene while writing it, a target of its own with history (and its reset on a camera cut),
// a compute pass writing a target that a second pass shows through GetRenderPassTexture, a mesh
// pass writing depth, a pass in a render target's view, a pass under TAA, and mistakes in the
// description.
// Usage: render_pass_test d3d12|vulkan SHADER_FOLDER
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "poligon/render/renderer.h"
#include "poligon/render/shader_package.h"
#include "test_support.h"

namespace {

constexpr int kSize = 256;

const std::uint8_t* PixelAt(const poligon::Image& image, int x, int y) {
    return &image.pixels[static_cast<size_t>(y * image.width + x) * 4];
}

bool Near(int value, int expected, int tolerance) {
    return std::abs(value - expected) <= tolerance;
}

bool IsRed(const std::uint8_t* pixel) {
    return pixel[0] > 200 && pixel[1] < 40 && pixel[2] < 40;
}

bool IsGreen(const std::uint8_t* pixel) {
    return pixel[1] > 200 && pixel[0] < 40 && pixel[2] < 40;
}

bool SamePixel(const std::uint8_t* a, const std::uint8_t* b, int tolerance) {
    return Near(a[0], b[0], tolerance) && Near(a[1], b[1], tolerance) && Near(a[2], b[2], tolerance);
}

// sRGB encoding of a linear value, as the output image stores it.
int SrgbByte(float linear) {
    const float encoded = linear <= 0.0031308f ? linear * 12.92f : 1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f;
    return static_cast<int>(std::lround(encoded * 255.0f));
}

// A camera straight above the origin looking down, with -Z at the top of the picture.
poligon::Camera TopDown(double x, float height) {
    poligon::Camera camera;
    camera.position = {x, height, 0.0};
    camera.target = {x, 0.0, 0.0};
    camera.up = {0.0f, 0.0f, -1.0f};
    return camera;
}

poligon::DirectionalLight FlatLight() {
    poligon::DirectionalLight light;
    light.color = {0.0f, 0.0f, 0.0f, 1.0f};
    light.ambient = {1.0f, 1.0f, 1.0f, 1.0f};
    return light;
}

bool LoadPackage(const std::string& folder, const char* name, poligon::ShaderPackage& package) {
    std::string error;
    if (!poligon::LoadShaderPackage((folder + "/" + name + ".pshader").c_str(), package, error)) {
        std::printf("%s\n", error.c_str());
        return false;
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    using test::Expect;
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // every line out at once, also before a crash

    poligon::GraphicsBackend backend = poligon::GraphicsBackend::Default;
    if (argc == 3 && std::strcmp(argv[1], "d3d12") == 0) {
        backend = poligon::GraphicsBackend::Direct3D12;
    } else if (argc == 3 && std::strcmp(argv[1], "vulkan") == 0) {
        backend = poligon::GraphicsBackend::Vulkan;
    } else {
        std::printf("usage: render_pass_test d3d12|vulkan SHADER_FOLDER\n");
        return 2;
    }
    const std::string folder = argv[2];
    poligon::ShaderPackage mark_package, swap_package, count_package, ramp_package, show_package, mesh_package;
    if (!LoadPackage(folder, "pass_mark", mark_package) || !LoadPackage(folder, "pass_swap", swap_package) ||
        !LoadPackage(folder, "pass_count", count_package) || !LoadPackage(folder, "pass_ramp", ramp_package) ||
        !LoadPackage(folder, "pass_show", show_package) || !LoadPackage(folder, "pass_mesh", mesh_package)) {
        return 1;
    }
    Expect(mark_package.kind == poligon::ShaderPackageKind::RenderPass, "a pass package is a render pass");
    Expect(mark_package.FindParameter("color") != nullptr && mark_package.FindParameter("region") != nullptr,
           "the package lists the pass's parameters");
    Expect(((count_package.flags >> poligon::kShaderPassOutputShift) & 0xFu) == 2u, "the package counts the pass's outputs");
    Expect(ramp_package.paths == poligon::kShaderPassCompute && ramp_package.variants.size() == 1 &&
               ramp_package.variants[0].threads[0] == 8 && ramp_package.variants[0].threads[1] == 4,
           "a compute pass keeps its thread group size");

    poligon::RendererConfig config;
    config.width = kSize;
    config.height = kSize;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;
    config.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    config.post.tone_mapping = poligon::ToneMapping::None;
    poligon::Renderer renderer(config);
    std::string error;

    // --- Mistakes in the description ---
    {
        poligon::RenderPassDesc desc;
        desc.shader = &mark_package;
        Expect(renderer.CreateRenderPass(desc, error).id == 0, "outputs that do not match PassOutput are refused");
        std::printf("  no outputs: %s\n", error.c_str());
        desc.outputs = {{"nothing", poligon::RenderPassBlend::Replace}};
        Expect(renderer.CreateRenderPass(desc, error).id == 0, "an output naming no target is refused");
        std::printf("  unknown output: %s\n", error.c_str());
        poligon::RenderPassDesc count_desc;
        count_desc.shader = &count_package;
        count_desc.targets = {{"count", poligon::RenderPassFormat::R32Float, 1.0f, false}};
        count_desc.outputs = {{"scene"}, {"count"}};
        Expect(renderer.CreateRenderPass(count_desc, error).id == 0, "a history read of a target that keeps none is refused");
        std::printf("  no history: %s\n", error.c_str());
        poligon::RenderPassDesc mesh_desc;
        mesh_desc.shader = &mesh_package;
        mesh_desc.point = poligon::RenderPassPoint::AfterWater;
        mesh_desc.outputs = {{"scene"}};
        Expect(renderer.CreateRenderPass(mesh_desc, error).id == 0, "PASS_WRITES_DEPTH away from AfterOpaque is refused");
        std::printf("  depth at AfterWater: %s\n", error.c_str());
        Expect(renderer.CreateRenderPass(poligon::RenderPassDesc{}, error).id == 0, "a description without a shader is refused");
    }

    const poligon::MeshHandle plane = renderer.CreatePlaneMesh();
    const poligon::MeshHandle cube = renderer.CreateCubeMesh();
    const poligon::DirectionalLight light = FlatLight();
    poligon::Environment environment;
    environment.shadows = false;
    const poligon::Color ground_color{0.2f, 0.2f, 0.6f, 1.0f};
    const auto draw_ground = [&]() {
        renderer.DrawMesh(plane, glm::dvec3(0.0), glm::scale(glm::mat4(1.0f), {40.0f, 1.0f, 40.0f}), ground_color);
    };
    poligon::Image control;
    renderer.BeginFrame(TopDown(0.0, 10.0f), light, environment);
    draw_ground();
    renderer.EndFrame();
    renderer.CaptureFrame(control);

    // --- A full-screen pass at each point: the left quarter red, the rest untouched ---
    const poligon::RenderPassPoint points[] = {
        poligon::RenderPassPoint::AfterOpaque,       poligon::RenderPassPoint::AfterWater,
        poligon::RenderPassPoint::BeforeBlend,       poligon::RenderPassPoint::AfterBlend,
        poligon::RenderPassPoint::BeforeToneMapping, poligon::RenderPassPoint::AfterToneMapping,
        poligon::RenderPassPoint::AfterOverlay};
    for (int p = 0; p < poligon::kRenderPassPointCount; ++p) {
        poligon::RenderPassDesc desc;
        desc.point = points[p];
        desc.shader = &mark_package;
        desc.outputs = {{"scene", poligon::RenderPassBlend::Alpha}};
        const poligon::RenderPassHandle mark = renderer.CreateRenderPass(desc, error);
        Expect(mark.id != 0, "a full-screen pass is made");
        if (mark.id == 0) {
            std::printf("  %s\n", error.c_str());
            return test::ExitCode();
        }
        Expect(renderer.GetRenderPassInfo(mark).pipeline_count == 1, "its pipeline is made when it is created");
        renderer.BeginFrame(TopDown(0.0, 10.0f), light, environment);
        draw_ground();
        poligon::RenderPassCall call(mark);
        Expect(call.SetParameter("color", glm::vec4(p < 5 ? 4.0f : 1.0f, 0.0f, 0.0f, 1.0f)), "SetParameter float4 on a call");
        renderer.DrawRenderPass(call);
        renderer.EndFrame();
        poligon::Image image;
        renderer.CaptureFrame(image);
        std::printf("  point %d: left %d %d %d, right %d %d %d (control %d %d %d)\n", p, PixelAt(image, 20, 128)[0],
                    PixelAt(image, 20, 128)[1], PixelAt(image, 20, 128)[2], PixelAt(image, 200, 128)[0], PixelAt(image, 200, 128)[1],
                    PixelAt(image, 200, 128)[2], PixelAt(control, 200, 128)[0], PixelAt(control, 200, 128)[1],
                    PixelAt(control, 200, 128)[2]);
        Expect(IsRed(PixelAt(image, 20, 128)), "the pass's color shows where it marked");
        Expect(SamePixel(PixelAt(image, 200, 128), PixelAt(control, 200, 128), 1), "the rest of the picture is untouched");
        renderer.DestroyRenderPass(mark);
    }
    {
        poligon::RenderPassDesc desc;
        desc.shader = &mark_package;
        desc.outputs = {{"scene", poligon::RenderPassBlend::Alpha}};
        poligon::RenderPassCall call(poligon::RenderPassHandle{1, &mark_package});
        std::string message;
        Expect(!call.SetParameter("color", 1.0f, &message), "a float for a float4 is refused");
        std::printf("  wrong type: %s\n", message.c_str());
        Expect(!call.SetParameter("no_such", 1.0f, &message), "an unknown parameter is refused");
        Expect(!call.SetTexture("no_such", poligon::TextureHandle{1}, &message), "an unknown texture is refused");
    }

    // --- Reading the scene while writing it ---
    {
        poligon::RenderPassDesc desc;
        desc.point = poligon::RenderPassPoint::AfterToneMapping;
        desc.shader = &swap_package;
        desc.outputs = {{"scene"}};
        const poligon::RenderPassHandle swap = renderer.CreateRenderPass(desc, error);
        Expect(swap.id != 0, "a pass reading the scene is made");
        renderer.BeginFrame(TopDown(0.0, 10.0f), light, environment);
        draw_ground();
        renderer.DrawRenderPass(poligon::RenderPassCall(swap));
        renderer.EndFrame();
        poligon::Image image;
        renderer.CaptureFrame(image);
        const std::uint8_t* pixel = PixelAt(image, 128, 128);
        const std::uint8_t* before = PixelAt(control, 128, 128);
        std::printf("  swapped: %d %d %d from %d %d %d\n", pixel[0], pixel[1], pixel[2], before[0], before[1], before[2]);
        Expect(Near(pixel[0], before[2], 1) && Near(pixel[1], before[1], 1) && Near(pixel[2], before[0], 1),
               "the pass reads the scene as it was and writes it back");
        renderer.DestroyRenderPass(swap);
    }

    // --- A target with history: counts frames, starts again after a camera cut ---
    {
        poligon::RenderPassDesc desc;
        desc.point = poligon::RenderPassPoint::AfterToneMapping;
        desc.shader = &count_package;
        desc.targets = {{"count", poligon::RenderPassFormat::R32Float, 1.0f, true}};
        desc.outputs = {{"scene"}, {"count"}};
        const poligon::RenderPassHandle count = renderer.CreateRenderPass(desc, error);
        Expect(count.id != 0, "a pass with a target of its own is made");
        if (count.id == 0) {
            std::printf("  %s\n", error.c_str());
            return test::ExitCode();
        }
        poligon::Image image;
        for (int frame = 0; frame < 4; ++frame) {
            renderer.BeginFrame(TopDown(0.0, 10.0f), light, environment);
            renderer.DrawRenderPass(poligon::RenderPassCall(count));
            renderer.EndFrame();
        }
        renderer.CaptureFrame(image);
        std::printf("  count after 4 frames: %d (expected %d)\n", PixelAt(image, 128, 128)[0], SrgbByte(4.0f / 16.0f));
        Expect(Near(PixelAt(image, 128, 128)[0], SrgbByte(4.0f / 16.0f), 2), "the history carries the count from frame to frame");
        renderer.BeginFrame(TopDown(100.0, 10.0f), light, environment);  // a camera cut
        renderer.DrawRenderPass(poligon::RenderPassCall(count));
        renderer.EndFrame();
        renderer.CaptureFrame(image);
        std::printf("  count after a cut: %d (expected %d)\n", PixelAt(image, 128, 128)[0], SrgbByte(1.0f / 16.0f));
        Expect(Near(PixelAt(image, 128, 128)[0], SrgbByte(1.0f / 16.0f), 2), "a camera cut leaves the history out");
        renderer.DestroyRenderPass(count);
    }

    // --- A compute pass writes a target; a full-screen pass shows it ---
    {
        poligon::RenderPassDesc ramp_desc;
        ramp_desc.point = poligon::RenderPassPoint::AfterToneMapping;
        ramp_desc.shader = &ramp_package;
        ramp_desc.targets = {{"ramp", poligon::RenderPassFormat::Rgba16Float, 0.5f}};
        const poligon::RenderPassHandle ramp = renderer.CreateRenderPass(ramp_desc, error);
        Expect(ramp.id != 0, "a compute pass is made");
        if (ramp.id == 0) {
            std::printf("  %s\n", error.c_str());
            return test::ExitCode();
        }
        poligon::RenderPassDesc show_desc;
        show_desc.point = poligon::RenderPassPoint::AfterToneMapping;
        show_desc.shader = &show_package;
        show_desc.outputs = {{"scene"}};
        const poligon::RenderPassHandle show = renderer.CreateRenderPass(show_desc, error);
        Expect(show.id != 0, "a pass showing a texture is made");
        const poligon::TextureHandle ramp_texture = renderer.GetRenderPassTexture(ramp, "ramp");
        renderer.BeginFrame(TopDown(0.0, 10.0f), light, environment);
        renderer.DrawRenderPass(poligon::RenderPassCall(ramp));
        poligon::RenderPassCall show_call(show);
        Expect(show_call.SetTexture("picture", ramp_texture), "SetTexture on a call");
        renderer.DrawRenderPass(show_call);
        renderer.EndFrame();
        poligon::Image image;
        renderer.CaptureFrame(image);
        std::printf("  ramp: %d at the left, %d in the middle, %d at the right\n", PixelAt(image, 2, 128)[0], PixelAt(image, 128, 128)[0],
                    PixelAt(image, 253, 128)[0]);
        Expect(PixelAt(image, 2, 128)[0] < 40 && Near(PixelAt(image, 128, 128)[0], SrgbByte(0.5f), 6) && PixelAt(image, 253, 128)[0] > 245,
               "the compute pass's ramp reaches the picture through GetRenderPassTexture");
        renderer.DestroyRenderPass(show);
        renderer.DestroyRenderPass(ramp);
    }

    // --- A mesh pass writing depth: hidden by the scene in front, hiding its own later cubes ---
    {
        poligon::RenderPassDesc desc;
        desc.point = poligon::RenderPassPoint::AfterOpaque;
        desc.shader = &mesh_package;
        desc.outputs = {{"scene"}};
        const poligon::RenderPassHandle mesh = renderer.CreateRenderPass(desc, error);
        Expect(mesh.id != 0, "a mesh pass is made");
        if (mesh.id == 0) {
            std::printf("  %s\n", error.c_str());
            return test::ExitCode();
        }
        renderer.BeginFrame(TopDown(0.0, 10.0f), light, environment);
        draw_ground();
        // The scene: a white pillar at x = -2.5, its top at 3 m, above the cubes.
        renderer.DrawMesh(cube, glm::dvec3(-2.5, 0.0, 0.0), glm::scale(glm::mat4(1.0f), {1.0f, 6.0f, 1.0f}),
                          poligon::Color{1.0f, 1.0f, 1.0f, 1.0f});
        // A green cube of 2 m with its top at 1 m, then a wide red slab with its top at 0.5 m.
        const glm::mat4 green = glm::scale(glm::mat4(1.0f), {2.0f, 2.0f, 2.0f});
        poligon::RenderPassCall first(mesh);
        first.mesh = cube;
        first.transforms = &green;
        first.instance_count = 1;
        renderer.DrawRenderPass(first);
        const glm::mat4 slab[2] = {glm::scale(glm::mat4(1.0f), {7.0f, 1.0f, 2.0f}),
                                   glm::scale(glm::translate(glm::mat4(1.0f), {0.0f, 0.0f, 3.0f}), {7.0f, 1.0f, 1.0f})};
        poligon::RenderPassCall second(mesh);
        second.SetParameter("color", glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
        second.mesh = cube;
        second.transforms = slab;
        second.instance_count = 2;
        renderer.DrawRenderPass(second);
        renderer.EndFrame();
        poligon::Image image;
        renderer.CaptureFrame(image);
        const auto pixel_of = [](float x, float z, float height) {
            const float half = height * std::tan(glm::radians(30.0f));
            return glm::ivec2(static_cast<int>((x / half * 0.5f + 0.5f) * kSize), static_cast<int>((z / half * 0.5f + 0.5f) * kSize));
        };
        const glm::ivec2 middle = pixel_of(0.0f, 0.0f, 9.0f);
        const glm::ivec2 slab_side = pixel_of(2.5f, 0.0f, 9.5f);
        const glm::ivec2 slab_row = pixel_of(0.0f, 3.0f, 9.5f);
        const glm::ivec2 pillar = pixel_of(-2.5f, 0.0f, 7.0f);
        std::printf("  mesh pass: middle %d %d %d, slab %d %d %d, second instance %d %d %d, pillar %d %d %d\n",
                    PixelAt(image, middle.x, middle.y)[0], PixelAt(image, middle.x, middle.y)[1], PixelAt(image, middle.x, middle.y)[2],
                    PixelAt(image, slab_side.x, slab_side.y)[0], PixelAt(image, slab_side.x, slab_side.y)[1],
                    PixelAt(image, slab_side.x, slab_side.y)[2], PixelAt(image, slab_row.x, slab_row.y)[0],
                    PixelAt(image, slab_row.x, slab_row.y)[1], PixelAt(image, slab_row.x, slab_row.y)[2],
                    PixelAt(image, pillar.x, pillar.y)[0], PixelAt(image, pillar.x, pillar.y)[1], PixelAt(image, pillar.x, pillar.y)[2]);
        Expect(IsGreen(PixelAt(image, middle.x, middle.y)), "the first cube shows, and the later slab under it stays hidden");
        Expect(IsRed(PixelAt(image, slab_side.x, slab_side.y)), "the slab shows beside the cube");
        Expect(IsRed(PixelAt(image, slab_row.x, slab_row.y)), "the call's second instance shows");
        Expect(PixelAt(image, pillar.x, pillar.y)[0] > 200 && PixelAt(image, pillar.x, pillar.y)[1] > 200 &&
                   PixelAt(image, pillar.x, pillar.y)[2] > 200,
               "the scene's pillar in front hides the pass's slab");
        renderer.DestroyRenderPass(mesh);
    }

    // --- In a render target's view, and under TAA ---
    {
        poligon::RenderPassDesc desc;
        desc.point = poligon::RenderPassPoint::AfterOpaque;
        desc.shader = &mark_package;
        desc.outputs = {{"scene", poligon::RenderPassBlend::Alpha}};
        const poligon::RenderPassHandle mark = renderer.CreateRenderPass(desc, error);
        const poligon::RenderTargetHandle target = renderer.CreateRenderTarget(128, 128);
        renderer.BeginFrame(TopDown(0.0, 10.0f), light, environment, target);
        draw_ground();
        poligon::RenderPassCall call(mark);
        call.SetParameter("color", glm::vec4(0.0f, 4.0f, 0.0f, 1.0f));
        call.SetParameter("region", glm::vec4(0.0f, 0.0f, 1.0f, 1.0f));
        renderer.DrawRenderPass(call);
        renderer.EndFrame();
        // The window shows the target's picture on a plane filling the view.
        poligon::Material screen;
        screen.texture = renderer.GetRenderTargetTexture(target);
        screen.roughness = 1.0f;
        renderer.BeginFrame(TopDown(0.0, 10.0f), light, environment);
        renderer.DrawMesh(plane, glm::dvec3(0.0), glm::scale(glm::mat4(1.0f), {20.0f, 1.0f, 20.0f}), screen);
        renderer.EndFrame();
        poligon::Image image;
        renderer.CaptureFrame(image);
        std::printf("  render target: %d %d %d\n", PixelAt(image, 128, 128)[0], PixelAt(image, 128, 128)[1], PixelAt(image, 128, 128)[2]);
        Expect(IsGreen(PixelAt(image, 128, 128)), "a pass runs in a render target's frame");
        renderer.DestroyRenderTarget(target);

        poligon::PostSettings post = renderer.GetPostSettings();
        post.temporal_aa = true;
        renderer.SetPostSettings(post);
        for (int frame = 0; frame < 8; ++frame) {
            renderer.BeginFrame(TopDown(0.0, 10.0f), light, environment);
            draw_ground();
            renderer.DrawRenderPass(poligon::RenderPassCall(mark));
            renderer.EndFrame();
        }
        renderer.CaptureFrame(image);
        std::printf("  under TAA: left %d %d %d\n", PixelAt(image, 20, 128)[0], PixelAt(image, 20, 128)[1], PixelAt(image, 20, 128)[2]);
        Expect(IsRed(PixelAt(image, 20, 128)), "what a pass draws before TAA stays through TAA");
        renderer.DestroyRenderPass(mark);
    }
    return test::ExitCode();
}
