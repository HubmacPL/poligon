// Checks a game's material shader (docs/en/shaders.md) built by poligon_shader_tool at build time
// (shaders/test_material.material.hlsl): its parameters and texture set by name, its draw data,
// its Surface's emission, its Light replacing the engine's formula, its Vertex moving geometry
// (in the picture, in the shadow pass and in motion vectors), the mesh, instanced, skinned and
// impostor paths (an impostor baked by the shader), blending, and names or types that do not fit.
// The second package (shaders/test_extra.material.hlsl) reads the extra vertex stream.
// Usage: material_shader_test d3d12|vulkan PACKAGE.pshader EXTRA_PACKAGE.pshader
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

const std::uint8_t* PixelAt(const poligon::Image& image, glm::ivec2 pixel) {
    return &image.pixels[static_cast<size_t>(pixel.y * image.width + pixel.x) * 4];
}

bool Near(int value, int expected, int tolerance) {
    return std::abs(value - expected) <= tolerance;
}

// A camera straight above the origin looking down, with -Z at the top of the picture.
poligon::Camera TopDown(float height) {
    poligon::Camera camera;
    camera.position = {0.0, height, 0.0};
    camera.target = {0.0, 0.0, 0.0};
    camera.up = {0.0f, 0.0f, -1.0f};
    return camera;
}

glm::ivec2 ToPixel(const poligon::Camera& camera, glm::vec3 position) {
    const glm::mat4 view = glm::lookAt(glm::vec3(camera.position), glm::vec3(camera.target), camera.up);
    const glm::mat4 projection = glm::perspective(glm::radians(camera.vertical_fov_degrees), 1.0f, camera.near_plane, camera.far_plane);
    const glm::vec4 clip = projection * view * glm::vec4(position, 1.0f);
    return {static_cast<int>((clip.x / clip.w * 0.5f + 0.5f) * kSize), static_cast<int>((0.5f - clip.y / clip.w * 0.5f) * kSize)};
}

poligon::DirectionalLight FlatLight(float brightness) {
    poligon::DirectionalLight light;
    light.color = {0.0f, 0.0f, 0.0f, 1.0f};
    light.ambient = {brightness, brightness, brightness, 1.0f};
    return light;
}

const glm::mat4 kIdentity(1.0f);

} // namespace

int main(int argc, char** argv) {
    using test::Expect;
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // every line out at once, also before a crash

    poligon::GraphicsBackend backend = poligon::GraphicsBackend::Default;
    if (argc == 4 && std::strcmp(argv[1], "d3d12") == 0) {
        backend = poligon::GraphicsBackend::Direct3D12;
    } else if (argc == 4 && std::strcmp(argv[1], "vulkan") == 0) {
        backend = poligon::GraphicsBackend::Vulkan;
    } else {
        std::printf("usage: material_shader_test d3d12|vulkan PACKAGE.pshader EXTRA_PACKAGE.pshader\n");
        return 2;
    }
    poligon::ShaderPackage package;
    std::string error;
    if (!poligon::LoadShaderPackage(argv[2], package, error)) {
        std::printf("%s\n", error.c_str());
        return 1;
    }
    Expect(package.FindParameter("tint") != nullptr && package.FindParameter("mode") != nullptr, "the package lists the parameters");
    Expect(package.FindTexture("pattern") != nullptr, "the package lists the texture");

    poligon::RendererConfig config;
    config.width = kSize;
    config.height = kSize;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;
    config.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    config.post.tone_mapping = poligon::ToneMapping::None;
    // One renderer at a time: closing one shuts SDL's video down for the process.
    {
        poligon::Renderer renderer(config);
        const poligon::MaterialShaderHandle shader = renderer.CreateMaterialShader(package, error);
        Expect(shader.id != 0, "the material shader is made");
        if (shader.id == 0) {
            std::printf("  %s\n", error.c_str());
            return test::ExitCode();
        }
        const poligon::Renderer::MaterialShaderInfo info = renderer.GetMaterialShaderInfo(shader);
        std::printf("  material shader: %d pipelines in %.1f ms\n", info.pipeline_count, info.create_milliseconds);
        Expect(info.pipeline_count > 0, "its pipelines are made when it is created");

        const poligon::MeshHandle plane = renderer.CreatePlaneMesh();
        poligon::TextureOptions data_texture;
        data_texture.is_color = false;
        const poligon::TextureHandle gray = renderer.CreateTexture(poligon::MakeSolidImage(4, 4, 128, 128, 128), data_texture);

        poligon::Material material;
        material.SetShader(shader);
        Expect(material.SetTexture("pattern", gray), "SetTexture by name");
        Expect(material.SetParameter("tint", glm::vec3(1.0f, 0.5f, 0.0f)), "SetParameter float3");
        std::string message;
        Expect(!material.SetParameter("tint", 1.0f, &message), "a float for a float3 is refused");
        std::printf("  wrong type: %s\n", message.c_str());
        Expect(!material.SetParameter("no_such", 1.0f, &message), "an unknown name is refused");
        std::printf("  unknown name: %s\n", message.c_str());
        Expect(material.SetParameter("mode", 2), "SetParameter int");
        Expect(!material.SetTexture("no_such_texture", gray), "an unknown texture is refused");

        poligon::Environment environment;
        environment.shadows = false;
        const poligon::Camera camera = TopDown(10.0f);
        const glm::ivec2 middle = ToPixel(camera, {0.0f, 0.0f, 0.0f});
        poligon::Image frame;
        const auto draw_one = [&](const poligon::Material& look, const poligon::DirectionalLight& light, const glm::mat4& transform) {
            renderer.BeginFrame(camera, light, environment);
            renderer.DrawMesh(plane, glm::dvec3(0.0), transform, look);
            renderer.EndFrame();
            renderer.CaptureFrame(frame);
        };
        const glm::mat4 floor = glm::scale(kIdentity, {40.0f, 1.0f, 40.0f});

        // --- Surface: the texture (0.5) times the tint, under even light of 1 ---
        draw_one(material, FlatLight(1.0f), floor);
        {
            const std::uint8_t* pixel = PixelAt(frame, middle);
            std::printf("  surface: %d %d %d (expected 188 137 0)\n", pixel[0], pixel[1], pixel[2]);
            Expect(Near(pixel[0], 188, 2) && Near(pixel[1], 137, 2) && pixel[2] <= 2, "Surface reads its texture and parameter");
        }
        // --- Draw data and emission ---
        {
            poligon::Material look = material;
            Expect(look.SetDrawData("extra", glm::vec4(0.0f, 0.0f, 0.25f, 0.0f)), "SetDrawData by name");
            Expect(look.SetParameter("glow", glm::vec3(0.1f, 0.0f, 0.0f)), "SetParameter glow");
            draw_one(look, FlatLight(1.0f), floor);
            const std::uint8_t* pixel = PixelAt(frame, middle);
            // red 0.502 + 0.1 emission = 0.602 -> 203; blue 0.25 from the draw data -> 137.
            std::printf("  draw data and emission: %d %d %d (expected 203 137 137)\n", pixel[0], pixel[1], pixel[2]);
            Expect(Near(pixel[0], 203, 2) && Near(pixel[2], 137, 2), "draw data and emission reach the picture");
        }
        // --- Light: the material's formula replaces the engine's ---
        {
            poligon::DirectionalLight sun;
            sun.direction = {0.0f, -1.0f, 0.0f};
            sun.color = {1.0f, 1.0f, 1.0f, 1.0f};
            sun.ambient = {0.0f, 0.0f, 0.0f, 1.0f};
            poligon::Material flat = material;
            Expect(flat.SetParameter("flat_light", 0.5f), "SetParameter flat_light");
            draw_one(flat, sun, floor);
            const int custom_red = PixelAt(frame, middle)[0];
            draw_one(material, sun, floor);
            const int default_red = PixelAt(frame, middle)[0];
            // 0.502 x 0.5 = 0.251 -> 137; the engine's formula gives about the base color (188).
            std::printf("  light: custom %d (expected 137), default %d\n", custom_red, default_red);
            Expect(Near(custom_red, 137, 2), "Light's own formula lights the surface");
            Expect(default_red > 170, "without it the engine's formula holds");
        }
        // --- Vertex: the plane moved 3 m along x; its shadow moves with it ---
        {
            poligon::Material moved = material;
            Expect(moved.SetParameter("offset", glm::vec3(3.0f, 0.0f, 0.0f)), "SetParameter offset");
            const glm::mat4 small = glm::translate(kIdentity, {0.0f, 3.0f, 0.0f}) * glm::scale(kIdentity, {2.0f, 1.0f, 2.0f});
            poligon::Material white;
            white.roughness = 1.0f;
            poligon::DirectionalLight sun;
            sun.direction = glm::normalize(glm::vec3(-1.0f, -1.0f, 0.0f));
            sun.color = {1.0f, 1.0f, 1.0f, 1.0f};
            sun.ambient = {0.2f, 0.2f, 0.2f, 1.0f};
            poligon::Environment shadowed;
            shadowed.shadows = true;
            renderer.BeginFrame(camera, sun, shadowed);
            renderer.DrawMesh(plane, glm::dvec3(0.0), floor, white);
            renderer.DrawMesh(plane, glm::dvec3(0.0), small, moved);
            renderer.EndFrame();
            renderer.CaptureFrame(frame);
            // The plane is drawn at x = 3 (seen from above), not at 0; the sun, slanting towards -x,
            // throws its shadow 3 m to the left of it, onto the floor at x = 0.
            const int at_moved = PixelAt(frame, ToPixel(camera, {3.0f, 3.0f, 0.0f}))[1];
            const int floor_under_shadow = PixelAt(frame, ToPixel(camera, {-0.2f, 0.0f, 0.0f}))[0];
            const int floor_where_unmoved_shadow = PixelAt(frame, ToPixel(camera, {-3.0f, 0.0f, 0.0f}))[0];
            std::printf("  vertex: plane at x 3 green %d; floor in the moved shadow %d, where the unmoved shadow would be %d\n",
                        at_moved, floor_under_shadow, floor_where_unmoved_shadow);
            Expect(at_moved > 60, "Vertex moves the plane in the picture");
            Expect(floor_under_shadow + 40 < floor_where_unmoved_shadow, "the shadow pass draws the moved geometry");
        }
        // --- Paths: instanced and skinned give the same picture as the mesh path ---
        {
            draw_one(material, FlatLight(1.0f), floor);
            const int mesh_red = PixelAt(frame, middle)[0];
            renderer.BeginFrame(camera, FlatLight(1.0f), environment);
            renderer.DrawMeshInstances(plane, material, glm::dvec3(0.0), &floor, 1);
            renderer.EndFrame();
            renderer.CaptureFrame(frame);
            const int instanced_red = PixelAt(frame, middle)[0];
            // A skinned plane: four vertices on one joint.
            const poligon::MeshVertex vertices[4] = {{{-0.5f, 0.0f, -0.5f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 0.0f}},
                                                     {{0.5f, 0.0f, -0.5f}, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 0.0f}},
                                                     {{0.5f, 0.0f, 0.5f}, {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f}, {1.0f, 1.0f}},
                                                     {{-0.5f, 0.0f, 0.5f}, {0.0f, 1.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, 1.0f}}};
            poligon::SkinVertex skin[4];
            for (poligon::SkinVertex& entry : skin) {
                entry.weights[0] = 1.0f;
            }
            const std::uint32_t indices[6] = {0, 2, 1, 0, 3, 2};
            const poligon::MeshHandle skinned = renderer.CreateSkinnedMesh(vertices, skin, 4, indices, 6);
            renderer.BeginFrame(camera, FlatLight(1.0f), environment);
            renderer.DrawSkinnedMesh(skinned, glm::dvec3(0.0), floor, material, &kIdentity, 1);
            renderer.EndFrame();
            renderer.CaptureFrame(frame);
            const int skinned_red = PixelAt(frame, middle)[0];
            std::printf("  paths: mesh %d, instanced %d, skinned %d\n", mesh_red, instanced_red, skinned_red);
            Expect(Near(instanced_red, mesh_red, 1), "the instanced path draws the material");
            Expect(Near(skinned_red, mesh_red, 1), "the skinned path draws the material");
        }
        // --- Impostor: baked by the shader's Surface, lit by its Light ---
        {
            poligon::ImpostorPart part;
            part.mesh = plane;
            part.material = material;
            poligon::Impostor pictures;
            renderer.BakeImpostor(&part, 1, 5, 32, pictures);
            // The middle frame of 5 x 5 looks straight down at the plane: its base color, sRGB-encoded.
            const int bake_x = pictures.color.width / 2;
            const int bake_y = pictures.color.height / 2;
            const std::uint8_t* baked = &pictures.color.pixels[static_cast<size_t>(bake_y * pictures.color.width + bake_x) * 4];
            std::printf("  baked color: %d %d %d %d (expected about 188 137 0 255)\n", baked[0], baked[1], baked[2], baked[3]);
            Expect(Near(baked[0], 188, 3) && Near(baked[1], 137, 3) && baked[3] > 200, "the shader's Surface bakes the impostor");
            const poligon::ImpostorHandle impostor = renderer.CreateImpostor(pictures);
            poligon::Material flat = material;
            flat.SetParameter("flat_light", 0.5f);
            poligon::DirectionalLight sun;
            sun.direction = {0.0f, -1.0f, 0.0f};
            sun.ambient = {0.0f, 0.0f, 0.0f, 1.0f};
            renderer.BeginFrame(TopDown(4.0f), sun, environment);
            renderer.DrawImpostorInstances(impostor, glm::dvec3(0.0), &kIdentity, 1, poligon::InstanceOptions{}, flat);
            renderer.EndFrame();
            renderer.CaptureFrame(frame);
            const int impostor_red = PixelAt(frame, {kSize / 2, kSize / 2})[0];
            std::printf("  impostor lit by the material's Light: red %d (expected about 137)\n", impostor_red);
            Expect(Near(impostor_red, 137, 6), "the material's Light lights its impostor");
        }
        // --- Blending: half of the material over a white floor ---
        {
            poligon::Material glass = material;
            glass.blend = poligon::BlendMode::Blend;
            glass.color = {1.0f, 1.0f, 1.0f, 0.5f};
            poligon::Material white;
            white.roughness = 1.0f;
            renderer.BeginFrame(camera, FlatLight(1.0f), environment);
            renderer.DrawMesh(plane, glm::dvec3(0.0), floor, white);
            renderer.DrawMesh(plane, glm::dvec3(0.0), glm::translate(kIdentity, {0.0f, 1.0f, 0.0f}) * glm::scale(kIdentity, {4.0f, 1.0f, 4.0f}),
                              glass);
            renderer.EndFrame();
            renderer.CaptureFrame(frame);
            const std::uint8_t* pixel = PixelAt(frame, middle);
            // (0.502, 0.251, 0) x 0.5 + white x 0.5 = (0.751, 0.626, 0.5) -> 225 207 188.
            std::printf("  blended: %d %d %d (expected 225 207 188)\n", pixel[0], pixel[1], pixel[2]);
            Expect(Near(pixel[0], 225, 3) && Near(pixel[1], 207, 3) && Near(pixel[2], 188, 3), "the material blends");
        }

        // --- The extra vertex stream: a color and a value per vertex ---
        {
            poligon::ShaderPackage extra_package;
            Expect(poligon::LoadShaderPackage(argv[3], extra_package, error), "the extra stream's package loads");
            const poligon::MaterialShaderHandle extra_shader = renderer.CreateMaterialShader(extra_package, error);
            Expect(extra_shader.id != 0 && (extra_package.flags & poligon::kShaderVertexExtra) != 0,
                   "a material shader reading the extra stream is made");
            const poligon::MeshVertex corners[4] = {{{-0.5f, 0.0f, -0.5f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 0.0f}},
                                                    {{0.5f, 0.0f, -0.5f}, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 0.0f}},
                                                    {{0.5f, 0.0f, 0.5f}, {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f}, {1.0f, 1.0f}},
                                                    {{-0.5f, 0.0f, 0.5f}, {0.0f, 1.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, 1.0f}}};
            poligon::MeshVertexExtra extra[4];
            for (poligon::MeshVertexExtra& entry : extra) {
                entry.color = {0.5f, 0.0f, 0.0f, 1.0f};
                entry.data0 = {0.25f, 0.0f, 0.0f, 0.0f};
            }
            const std::uint32_t quad[6] = {0, 2, 1, 0, 3, 2};
            const poligon::MeshHandle extra_plane = renderer.CreateMesh(corners, extra, 4, quad, 6);
            poligon::Material colored;
            colored.SetShader(extra_shader);
            renderer.BeginFrame(camera, FlatLight(1.0f), environment);
            renderer.DrawMesh(extra_plane, glm::dvec3(0.0), floor, colored);
            renderer.EndFrame();
            renderer.CaptureFrame(frame);
            const std::uint8_t* streamed = PixelAt(frame, middle);
            // red 0.5 from the stream's color -> 188; blue 0.25 from data0 -> 137.
            std::printf("  extra stream: %d %d %d (expected 188 0 137)\n", streamed[0], streamed[1], streamed[2]);
            Expect(Near(streamed[0], 188, 2) && streamed[1] <= 2 && Near(streamed[2], 137, 2),
                   "the extra stream's color and data reach Vertex and Surface");
            renderer.DestroyMaterialShader(extra_shader);
        }

        renderer.DestroyMaterialShader(shader);
    }

    // --- Motion vectors of geometry Vertex moves over time ---
    {
        poligon::RendererConfig motion_config = config;
        motion_config.post.temporal_aa = true;
        motion_config.post.debug_view = poligon::DebugView::Motion;
        poligon::Renderer motion_renderer(motion_config);
        const poligon::Camera camera = TopDown(10.0f);
        poligon::Image frame;
        const poligon::MaterialShaderHandle motion_shader = motion_renderer.CreateMaterialShader(package, error);
        const poligon::MeshHandle motion_plane = motion_renderer.CreatePlaneMesh();
        poligon::Material swaying;
        swaying.SetShader(motion_shader);
        swaying.SetParameter("sway", 1.0f);
        poligon::Material still;
        still.SetShader(motion_shader);
        poligon::Environment moving;
        moving.shadows = false;
        const glm::mat4 left = glm::translate(kIdentity, {-2.5f, 0.0f, 0.0f}) * glm::scale(kIdentity, {2.0f, 1.0f, 2.0f});
        const glm::mat4 right = glm::translate(kIdentity, {2.5f, 0.0f, 0.0f}) * glm::scale(kIdentity, {2.0f, 1.0f, 2.0f});
        for (int i = 0; i < 3; ++i) {
            moving.wind_time = static_cast<float>(i) * 0.5f;
            motion_renderer.BeginFrame(camera, FlatLight(1.0f), moving);
            motion_renderer.DrawMesh(motion_plane, glm::dvec3(0.0), left, swaying);
            motion_renderer.DrawMesh(motion_plane, glm::dvec3(0.0), right, still);
            motion_renderer.EndFrame();
        }
        motion_renderer.CaptureFrame(frame);
        // The swaying plane is at x = -2.5 + 1.0 now (time 1); the still one at 2.5.
        const int swaying_red = PixelAt(frame, ToPixel(camera, {-1.5f, 0.0f, 0.0f}))[0];
        const int still_red = PixelAt(frame, ToPixel(camera, {2.5f, 0.0f, 0.0f}))[0];
        std::printf("  motion view: swaying %d, still %d (no motion: 188)\n", swaying_red, still_red);
        Expect(Near(still_red, 188, 4), "a still plane of the material has no motion");
        Expect(swaying_red < 170, "geometry Vertex moves over time has motion vectors");
    }

    return test::ExitCode();
}
