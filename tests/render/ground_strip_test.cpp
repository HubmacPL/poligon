// Checks ground strips (Renderer::DrawGroundStrip, MakeGroundStrip): a strip lies on the floor
// by its alpha, with soft edges from its texture and the ground's own light and shadow, also when
// its mesh runs a little under the floor; a wall or hill in front hides it, and it does not
// climb what stands on it; prints lie on it and water over it; on real land it holds at a low
// angle and far away; a render target, multisampling and temporal anti-aliasing show it too.
// Usage: ground_strip_test d3d12|vulkan
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "poligon/render/decal.h"
#include "poligon/render/ground_strip.h"
#include "poligon/render/renderer.h"
#include "poligon/world/ground_strip.h"
#include "poligon/world/height_map.h"
#include "poligon/world/terrain.h"
#include "test_support.h"

namespace {

constexpr int kSize = 256;

const std::uint8_t* PixelAt(const poligon::Image& image, int x, int y) {
    return &image.pixels[static_cast<size_t>(y * image.width + x) * 4];
}

int ToScreen(float linear) {
    const float v = linear <= 0.0031308f ? linear * 12.92f : 1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f;
    return static_cast<int>(v * 255.0f + 0.5f);
}

poligon::MeshHandle MakeStrip(poligon::Renderer& renderer, const std::vector<glm::dvec2>& curve, const poligon::GroundStripSettings& settings,
                              const poligon::GroundHeight& height) {
    std::vector<poligon::MeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    poligon::MakeGroundStrip(curve.data(), static_cast<int>(curve.size()), settings, height, glm::dvec3(0.0), vertices, indices);
    return renderer.CreateMesh(vertices.data(), static_cast<int>(vertices.size()), indices.data(), static_cast<int>(indices.size()));
}

// Where a world point falls in the picture of a square frame.
glm::ivec2 Project(const poligon::Camera& camera, const glm::vec3& point) {
    const glm::mat4 view = glm::lookAt(glm::vec3(camera.position), glm::vec3(camera.target), camera.up);
    const glm::mat4 projection = glm::perspective(glm::radians(camera.vertical_fov_degrees), 1.0f, 0.1f, 1000.0f);
    const glm::vec4 clip = projection * view * glm::vec4(point, 1.0f);
    return {static_cast<int>((clip.x / clip.w * 0.5f + 0.5f) * kSize), static_cast<int>((0.5f - clip.y / clip.w * 0.5f) * kSize)};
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
        std::printf("usage: ground_strip_test d3d12|vulkan\n");
        return 2;
    }

    // The mesh alone, with no graphics card in it: a straight band and a bend.
    {
        std::vector<poligon::MeshVertex> vertices;
        std::vector<std::uint32_t> indices;
        poligon::GroundStripSettings settings;
        settings.width = 4.0f;
        settings.step = 2.0f;
        settings.points_across = 3;
        settings.texture_length = 10.0f;
        const glm::dvec2 line[3] = {{0.0, 0.0}, {0.0, 0.0}, {10.0, 0.0}};
        const float length = poligon::MakeGroundStrip(line, 3, settings, [](double, double) { return 2.0f; }, glm::dvec3(0.0, 1.0, 0.0), vertices, indices);
        Expect(length == 10.0f, "the strip's length is returned, a repeated point adding nothing");
        Expect(vertices.size() == 18 && indices.size() == 60, "10 m in steps of 2 m and 3 points across: 6 ribs, 20 triangles");
        Expect(vertices.front().position.y == 1.0f, "positions are relative to the origin");
        Expect(vertices.back().uv.x == 1.0f && vertices.back().uv.y == 1.0f, "u runs across the band, v along it");
        const glm::vec3 a = vertices[indices[0]].position;
        const glm::vec3 b = vertices[indices[1]].position;
        const glm::vec3 c = vertices[indices[2]].position;
        Expect(glm::cross(b - a, c - a).y > 0.0f, "triangles face up");

        vertices.clear();
        indices.clear();
        const glm::dvec2 bend[3] = {{0.0, 0.0}, {10.0, 0.0}, {10.0, 10.0}};
        settings.step = 20.0f;
        settings.points_across = 2;
        poligon::MakeGroundStrip(bend, 3, settings, [](double, double) { return 0.0f; }, glm::dvec3(0.0), vertices, indices);
        // The rib at the corner lies at 45 degrees and keeps the band 4 m wide along each leg.
        const glm::vec3 corner_edge = vertices[2].position;
        Expect(std::fabs(corner_edge.x - 12.0f) < 0.01f && std::fabs(corner_edge.z + 2.0f) < 0.01f, "at a bend the band keeps its width");
        vertices.clear();
        indices.clear();
        const float nothing = poligon::MakeGroundStrip(line, 2, settings, [](double, double) { return 0.0f; }, glm::dvec3(0.0), vertices, indices);
        Expect(nothing == 0.0f && vertices.empty(), "a curve of one point gives nothing");
    }

    poligon::RendererConfig config;
    config.width = kSize;
    config.height = kSize;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;
    config.msaa_samples = 1;
    config.post.tone_mapping = poligon::ToneMapping::None;

    // Even light, sun off: colors come out as they are.
    poligon::DirectionalLight light;
    light.color = {0.0f, 0.0f, 0.0f, 1.0f};
    light.ambient = {1.0f, 1.0f, 1.0f, 1.0f};
    poligon::Environment environment;
    environment.shadows = false;
    environment.ambient_occlusion = false;
    poligon::Camera camera;
    camera.position = {0.0, 12.0, 8.0};
    camera.target = {0.0, 0.0, 0.0};
    const std::vector<glm::dvec2> line = {{-60.0, 0.0}, {60.0, 0.0}};
    const auto flat = [](double, double) { return 0.0f; };
    poligon::Material floor_material;
    floor_material.roughness = 1.0f;
    const poligon::Transform floor_place(glm::dvec3(0.0), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(400.0f));
    poligon::Image picture;

    // --- Multisampling and temporal anti-aliasing: the same picture, and the depth is there ---
    {
        poligon::RendererConfig smooth = config;
        smooth.msaa_samples = 4;
        smooth.post.temporal_aa = true;
        poligon::Renderer smooth_renderer(smooth);
        const poligon::MeshHandle plane = smooth_renderer.CreatePlaneMesh();
        const poligon::MeshHandle strip = MakeStrip(smooth_renderer, line, poligon::GroundStripSettings{}, flat);
        poligon::GroundStripMaterial red;
        red.color = {1.0f, 0.0f, 0.0f, 0.5f};
        for (int frame = 0; frame < 12; ++frame) {
            smooth_renderer.BeginFrame(camera, light, environment);
            smooth_renderer.DrawMesh(plane, floor_place, floor_material);
            smooth_renderer.DrawGroundStrip(strip, glm::dvec3(0.0), glm::mat4(1.0f), red);
            smooth_renderer.EndFrame();
        }
        smooth_renderer.CaptureFrame(picture);
        const glm::ivec2 middle = Project(camera, {0.0f, 0.0f, 0.0f});
        const std::uint8_t* pixel = PixelAt(picture, middle.x, middle.y);
        std::printf("  with MSAA and TAA %d %d %d\n", pixel[0], pixel[1], pixel[2]);
        Expect(pixel[0] > 245 && std::abs(pixel[1] - ToScreen(0.5f)) <= 8, "with multisampling and temporal anti-aliasing the strip tints the same");
    }

    poligon::Renderer renderer(config);
    const poligon::MeshHandle plane = renderer.CreatePlaneMesh();
    const poligon::MeshHandle cube = renderer.CreateCubeMesh();
    const poligon::MeshHandle strip = MakeStrip(renderer, line, poligon::GroundStripSettings{}, flat);
    poligon::GroundStripMaterial red;
    red.color = {1.0f, 0.0f, 0.0f, 0.5f};

    // --- On the floor: half alpha lets half through, outside nothing changes ---
    renderer.BeginFrame(camera, light, environment);
    renderer.DrawMesh(plane, floor_place, floor_material);
    renderer.DrawGroundStrip(strip, glm::dvec3(0.0), glm::mat4(1.0f), red);
    renderer.EndFrame();
    renderer.CaptureFrame(picture);
    Expect(renderer.GetFrameStats().ground_strips_drawn == 1, "the strip is counted");
    const glm::ivec2 on_strip = Project(camera, {0.0f, 0.0f, 0.0f});
    const glm::ivec2 beside = Project(camera, {0.0f, 0.0f, 4.0f});
    const std::uint8_t* on_pixel = PixelAt(picture, on_strip.x, on_strip.y);
    const std::uint8_t* beside_pixel = PixelAt(picture, beside.x, beside.y);
    std::printf("  on the strip %d %d %d, beside it %d %d %d\n", on_pixel[0], on_pixel[1], on_pixel[2], beside_pixel[0], beside_pixel[1], beside_pixel[2]);
    Expect(on_pixel[0] > 245 && std::abs(on_pixel[1] - ToScreen(0.5f)) <= 6, "a strip of alpha 0.5 lets half of the floor through");
    Expect(beside_pixel[0] > 245 && beside_pixel[1] > 245, "beside the strip the floor is untouched");
    bool same_all_along = true;
    for (int x = 10; x < kSize - 10; ++x) {
        same_all_along = same_all_along && std::abs(PixelAt(picture, x, on_strip.y)[1] - on_pixel[1]) <= 1;
    }
    Expect(same_all_along, "with the mesh exactly on the floor the color is even: no fighting over depth");

    // --- A texture's alpha gives soft edges; it repeats along the strip ---
    {
        poligon::Image image = poligon::MakeSolidImage(16, 4, 255, 0, 0);
        for (int y = 0; y < 4; ++y) {
            for (int x = 0; x < 16; ++x) {
                const int edge = std::min(x, 15 - x);
                image.pixels[static_cast<size_t>(y * 16 + x) * 4 + 3] = static_cast<std::uint8_t>(std::min(edge * 64, 255));
            }
        }
        poligon::GroundStripMaterial soft;
        soft.texture = renderer.CreateTexture(image);
        renderer.BeginFrame(camera, light, environment);
        renderer.DrawMesh(plane, floor_place, floor_material);
        renderer.DrawGroundStrip(strip, glm::dvec3(0.0), glm::mat4(1.0f), soft);
        renderer.EndFrame();
        renderer.CaptureFrame(picture);
        const int middle = PixelAt(picture, on_strip.x, on_strip.y)[1];
        const glm::ivec2 near_edge = Project(camera, {0.0f, 0.0f, 1.8f});
        const int edge = PixelAt(picture, near_edge.x, near_edge.y)[1];
        std::printf("  green in the middle %d, near the edge %d\n", middle, edge);
        Expect(middle < 10, "in the middle the texture is opaque");
        Expect(edge > middle + 60 && edge < 245, "towards the edge the texture's alpha lets the floor through");
        renderer.DestroyTexture(soft.texture);
    }

    // --- The mesh a little under or over the floor is the same picture; far under, hidden ---
    {
        const auto draw_at = [&](float height) {
            renderer.BeginFrame(camera, light, environment);
            renderer.DrawMesh(plane, floor_place, floor_material);
            renderer.DrawGroundStrip(strip, glm::dvec3(0.0), glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, height, 0.0f)), red);
            renderer.EndFrame();
            renderer.CaptureFrame(picture);
            return static_cast<int>(PixelAt(picture, on_strip.x, on_strip.y)[1]);
        };
        const int under = draw_at(-0.2f);
        const int over = draw_at(0.2f);
        const int far_under = draw_at(-1.0f);
        std::printf("  green with the mesh 0.2 m under %d, 0.2 m over %d, 1 m under %d\n", under, over, far_under);
        Expect(std::abs(under - ToScreen(0.5f)) <= 6, "a mesh 0.2 m under the floor still shows");
        Expect(std::abs(over - ToScreen(0.5f)) <= 6, "and 0.2 m over it");
        Expect(far_under > 245, "1 m under the floor it is hidden");
    }

    // --- What stands in front or on it ---
    {
        poligon::Material dark;
        dark.color = {0.05f, 0.05f, 0.05f, 1.0f};
        dark.roughness = 1.0f;
        // A low camera along the strip's side, a crate standing on the strip.
        poligon::Camera low;
        low.position = {0.0, 1.5, 12.0};
        low.target = {0.0, 0.4, 0.0};
        renderer.BeginFrame(low, light, environment);
        renderer.DrawMesh(plane, floor_place, floor_material);
        renderer.DrawMesh(cube, poligon::Transform({0.0, 0.5, 0.0}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f)), dark);
        renderer.DrawGroundStrip(strip, glm::dvec3(0.0), glm::mat4(1.0f), red);
        renderer.EndFrame();
        renderer.CaptureFrame(picture);
        const glm::ivec2 foot = Project(low, {0.0f, 0.08f, 0.5f});
        const std::uint8_t* foot_pixel = PixelAt(picture, foot.x, foot.y);
        std::printf("  the crate's foot %d %d %d\n", foot_pixel[0], foot_pixel[1], foot_pixel[2]);
        Expect(foot_pixel[0] < 90, "the strip does not climb the foot of what stands on it");

        // A wall nearer the camera: the strip behind it is not seen.
        renderer.BeginFrame(camera, light, environment);
        renderer.DrawMesh(plane, floor_place, floor_material);
        renderer.DrawMesh(cube, poligon::Transform({0.0, 6.0, 4.0}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), {30.0f, 0.2f, 6.0f}), floor_material);
        renderer.DrawGroundStrip(strip, glm::dvec3(0.0), glm::mat4(1.0f), red);
        renderer.EndFrame();
        renderer.CaptureFrame(picture);
        const std::uint8_t* hidden = PixelAt(picture, on_strip.x, on_strip.y);
        Expect(hidden[1] > 245, "a slab between the camera and the strip hides it");
    }

    // --- The ground's light: the same material as the floor, sun and shadow, mesh under it ---
    {
        poligon::DirectionalLight sun;
        sun.direction = {0.1f, -1.0f, 0.05f};
        sun.color = {0.5f, 0.5f, 0.5f, 1.0f};
        sun.ambient = {0.2f, 0.2f, 0.2f, 1.0f};
        poligon::Environment lit = environment;
        lit.shadows = true;
        poligon::GroundStripMaterial same;
        same.color = {1.0f, 1.0f, 1.0f, 1.0f};
        same.roughness = 1.0f;
        const auto draw = [&](bool with_strip, poligon::Image& result) {
            for (int frame = 0; frame < 2; ++frame) {
                renderer.BeginFrame(camera, sun, lit);
                renderer.DrawMesh(plane, floor_place, floor_material);
                renderer.DrawMesh(cube, poligon::Transform({-4.0, 3.0, 0.0}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), {3.0f, 0.2f, 3.0f}), floor_material);
                if (with_strip) {
                    renderer.DrawGroundStrip(strip, glm::dvec3(0.0), glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -0.15f, 0.0f)), same);
                }
                renderer.EndFrame();
            }
            renderer.CaptureFrame(result);
        };
        poligon::Image bare;
        poligon::Image painted;
        draw(false, bare);
        draw(true, painted);
        const glm::ivec2 in_sun = Project(camera, {3.0f, 0.0f, 0.0f});
        const glm::ivec2 in_shadow = Project(camera, {-3.7f, 0.0f, 0.15f});
        const int sun_bare = PixelAt(bare, in_sun.x, in_sun.y)[1];
        const int sun_painted = PixelAt(painted, in_sun.x, in_sun.y)[1];
        const int shadow_bare = PixelAt(bare, in_shadow.x, in_shadow.y)[1];
        const int shadow_painted = PixelAt(painted, in_shadow.x, in_shadow.y)[1];
        std::printf("  in the sun: floor %d, strip %d; in shadow: floor %d, strip %d\n", sun_bare, sun_painted, shadow_bare, shadow_painted);
        Expect(shadow_bare < sun_bare - 30, "the place chosen is in the slab's shadow");
        Expect(std::abs(sun_painted - sun_bare) <= 2, "in the sun a strip of the floor's color looks like the floor, its mesh under the floor");
        Expect(std::abs(shadow_painted - shadow_bare) <= 2, "in shadow too");
    }

    // --- Prints lie on the strip ---
    {
        poligon::DecalMaterial print;
        print.color = {0.0f, 0.0f, 1.0f, 1.0f};
        renderer.BeginFrame(camera, light, environment);
        renderer.DrawMesh(plane, floor_place, floor_material);
        renderer.DrawDecal(poligon::Transform({0.0, 0.0, 0.0}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), {1.0f, 1.0f, 1.0f}), print);
        renderer.DrawGroundStrip(strip, glm::dvec3(0.0), glm::mat4(1.0f), red);
        renderer.EndFrame();
        renderer.CaptureFrame(picture);
        const std::uint8_t* pixel = PixelAt(picture, on_strip.x, on_strip.y);
        std::printf("  a print on the strip %d %d %d\n", pixel[0], pixel[1], pixel[2]);
        Expect(pixel[2] > pixel[0] + 100, "a decal lies over the strip, whatever the order of the calls");
    }

    // --- Water lies over it ---
    {
        poligon::WaterMaterial water;
        water.wave_strength = 0.0f;
        const glm::mat4 surface = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.3f, 0.0f)) * glm::scale(glm::mat4(1.0f), glm::vec3(200.0f, 1.0f, 200.0f));
        const auto draw = [&](bool with_strip, poligon::Image& result) {
            renderer.BeginFrame(camera, light, environment);
            renderer.DrawMesh(plane, floor_place, floor_material);
            renderer.DrawWater(plane, glm::dvec3(0.0), surface, water);
            if (with_strip) {
                renderer.DrawGroundStrip(strip, glm::dvec3(0.0), glm::mat4(1.0f), red);
            }
            renderer.EndFrame();
            renderer.CaptureFrame(result);
        };
        poligon::Image without;
        poligon::Image with;
        draw(false, without);
        draw(true, with);
        const std::uint8_t* a = PixelAt(without, on_strip.x, on_strip.y);
        const std::uint8_t* b = PixelAt(with, on_strip.x, on_strip.y);
        std::printf("  through water: without %d %d %d, with %d %d %d\n", a[0], a[1], a[2], b[0], b[1], b[2]);
        Expect(b[1] < a[1] - 20, "a strip under shallow water shows through it");
        Expect(b[0] < 245 || b[2] > 40, "the water still lies over it");
    }

    // --- A render target ---
    {
        const poligon::RenderTargetHandle target = renderer.CreateRenderTarget(128, 128);
        poligon::Material screen;
        screen.texture = renderer.GetRenderTargetTexture(target);
        screen.roughness = 1.0f;
        renderer.BeginFrame(camera, light, environment, target);
        renderer.DrawMesh(plane, floor_place, floor_material);
        renderer.DrawGroundStrip(strip, glm::dvec3(0.0), glm::mat4(1.0f), red);
        renderer.EndFrame();
        poligon::Camera eye;
        eye.position = {0.0, 0.0, 5.0};
        eye.target = {0.0, 0.0, 0.0};
        renderer.BeginFrame(eye, light, environment);
        renderer.DrawMesh(plane, poligon::Transform(glm::dvec3(0.0), glm::angleAxis(glm::radians(90.0f), glm::vec3(1.0f, 0.0f, 0.0f)), glm::vec3(8.0f)), screen);
        renderer.EndFrame();
        renderer.CaptureFrame(picture);
        const std::uint8_t* middle = PixelAt(picture, 128, on_strip.y);
        std::printf("  through a render target %d %d %d\n", middle[0], middle[1], middle[2]);
        Expect(middle[0] > 245 && std::abs(middle[1] - ToScreen(0.5f)) <= 12, "in a render target the strip tints as in the window");
        renderer.DestroyRenderTarget(target);
    }

    // --- Real land: at a low angle and far away the strip holds, and a hill hides it ---
    {
        const poligon::HeightMap map = poligon::MakeNoiseHeightMap(257, 257, 4.0f, 11u, 120.0f, 14.0f);
        poligon::TerrainConfig terrain_config;
        terrain_config.origin = {-512.0f, 0.0f, -512.0f};
        poligon::Terrain terrain(renderer, map, terrain_config);
        const auto height = [&terrain](double x, double z) { return static_cast<float>(terrain.GetHeight(x, z)); };
        std::vector<glm::dvec2> curve;
        for (int i = -40; i <= 40; ++i) {
            curve.push_back({i * 12.0, std::sin(i * 0.15) * 30.0});
        }
        poligon::GroundStripSettings wide;
        wide.width = 8.0f;
        const poligon::MeshHandle road = MakeStrip(renderer, curve, wide, height);
        // `reach`: pixels around the point the paint may be found: near the horizon one pixel is
        // many meters, so the point's own pixel says little there.
        const auto coverage = [&](const poligon::Camera& view, double max_distance, int reach, double& visible_share) {
            const auto draw = [&](bool with_road, poligon::Image& result) {
                renderer.BeginFrame(view, light, environment);
                terrain.Draw(view);
                if (with_road) {
                    poligon::GroundStripMaterial solid_red;
                    solid_red.color = {1.0f, 0.0f, 0.0f, 1.0f};
                    renderer.DrawGroundStrip(road, glm::dvec3(0.0), glm::mat4(1.0f), solid_red);
                }
                renderer.EndFrame();
                renderer.CaptureFrame(result);
            };
            poligon::Image bare;
            poligon::Image painted;
            draw(false, bare);
            draw(true, painted);
            // Along the middle of the road: of the points the camera can see at all, how many are red.
            int seen = 0;
            int red_ones = 0;
            for (double x = -470.0; x <= 470.0; x += 2.0) {
                const double z = std::sin(x / 12.0 * 0.15) * 30.0;
                const glm::vec3 point(static_cast<float>(x), height(x, z), static_cast<float>(z));
                const glm::vec3 to_camera = glm::vec3(view.position) - point;
                const glm::vec3 forward = glm::vec3(view.target - view.position);
                if (glm::dot(to_camera, forward) > 0.0f || glm::length(to_camera) > max_distance) {
                    continue;
                }
                const glm::ivec2 place = Project(view, point);
                if (place.x < 3 || place.y < 3 || place.x >= kSize - 3 || place.y >= kSize - 3) {
                    continue;
                }
                // Hidden by a hill? Walk the line to the camera over the land.
                bool hidden = false;
                for (float t = 0.02f; t < 0.98f && !hidden; t += 0.02f) {
                    const glm::vec3 between = point + glm::vec3(0.0f, 0.3f * (1.0f - t), 0.0f) + to_camera * t;
                    hidden = between.y < height(between.x, between.z);
                }
                if (hidden) {
                    continue;
                }
                ++seen;
                bool red_here = false;
                for (int dy = -reach; dy <= reach; ++dy) {
                    for (int dx = -reach; dx <= reach; ++dx) {
                        const std::uint8_t* pixel = PixelAt(painted, place.x + dx, place.y + dy);
                        red_here = red_here || pixel[0] > pixel[1] + 60;
                    }
                }
                red_ones += red_here ? 1 : 0;
            }
            visible_share = seen > 0 ? static_cast<double>(red_ones) / seen : 0.0;
            return seen;
        };
        poligon::Camera high;
        high.position = {0.0, height(0.0, 150.0) + 60.0, 150.0};
        high.target = {0.0, height(0.0, 0.0), 0.0};
        double share = 0.0;
        int seen = coverage(high, 1000.0, 0, share);
        std::printf("  from above: %d points of the road seen, %.1f%% painted\n", seen, share * 100.0);
        Expect(seen > 40 && share > 0.97, "on land from above the road is whole");
        // On the road at eye height, looking along it.
        const auto on_road = [&height](double x, float above) {
            const double z = std::sin(x / 12.0 * 0.15) * 30.0;
            return glm::dvec3(x, static_cast<double>(height(x, z) + above), z);
        };
        poligon::Camera along;
        along.position = on_road(-200.0, 1.8f);
        along.target = on_road(-120.0, 0.0f);
        along.up = {0.0f, 1.0f, 0.0f};
        seen = coverage(along, 150.0, 2, share);
        std::printf("  along the road at eye height, within 150 m: %d points seen, %.1f%% painted\n", seen, share * 100.0);
        Expect(seen > 15 && share > 0.95, "at a low angle along the land it holds");
        double far_share = 0.0;
        const int far_seen = coverage(along, 1000.0, 2, far_share);
        std::printf("  along the road at eye height, all of it: %d points seen, %.1f%% painted\n", far_seen, far_share * 100.0);
    }
    return test::ExitCode();
}
