// Example: an occlusion map read with the second texture coordinates, and instances of one
// mesh in different brightness. A wall's checker texture repeats four times (uv, scaled by
// uv_scale); its occlusion map, darker towards a corner, covers it once (uv1, never scaled),
// the way game models bake shadows of a whole tree crown or building into a second set.
// The wall is drawn twice: on the left the map darkens ambient light only (glTF), on the
// right also the sun (Material::occlusion_direct = 1, as games that multiply a leaf's color
// by its occlusion map).
// In front, a row of cubes drawn in one call, each instance a little brighter.
// Usage: example_occlusion_map OUTPUT.png
#include <cstdio>

#include "poligon/render/renderer.h"

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: example_occlusion_map OUTPUT.png\n");
        return 2;
    }

    poligon::RendererConfig config;
    config.width = 640;
    config.height = 360;
    config.headless = true;
    poligon::Renderer renderer(config);
    const poligon::MeshHandle cube = renderer.CreateCubeMesh();

    // A 4 x 3 m wall facing +z. Both sets run 0..1 over it here; a model from a file brings
    // its own (glTF TEXCOORD_1, with occlusionTexture.texCoord = 1).
    const poligon::MeshVertex wall_vertices[4] = {{{-2.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}, {0.0f, 1.0f}},
                                                  {{2.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 1.0f}},
                                                  {{2.0f, 3.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f}},
                                                  {{-2.0f, 3.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {0.0f, 0.0f}}};
    const std::uint32_t wall_indices[6] = {0, 1, 2, 0, 2, 3};
    const poligon::MeshHandle wall = renderer.CreateMesh(wall_vertices, 4, wall_indices, 6);

    // A checker for the color (four squares); occlusion falling off towards the lower left corner.
    poligon::Image checker = poligon::MakeSolidImage(64, 64, 230, 230, 230);
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            if ((x < 32) != (y < 32)) {
                std::uint8_t* pixel = &checker.pixels[static_cast<size_t>(y * 64 + x) * 4];
                pixel[0] = 150;
                pixel[1] = 120;
                pixel[2] = 90;
            }
        }
    }
    poligon::Image occlusion = poligon::MakeSolidImage(64, 64, 255, 255, 255);
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            const float open = glm::clamp(glm::length(glm::vec2(static_cast<float>(x), static_cast<float>(63 - y))) / 64.0f, 0.15f, 1.0f);
            std::uint8_t* pixel = &occlusion.pixels[static_cast<size_t>(y * 64 + x) * 4];
            pixel[0] = pixel[1] = pixel[2] = static_cast<std::uint8_t>(open * 255.0f);
        }
    }
    poligon::TextureOptions data;
    data.is_color = false;  // occlusion is data, not a color

    poligon::Material plaster;
    plaster.texture = renderer.CreateTexture(checker);
    plaster.uv_scale = {4.0f, 3.0f};
    plaster.occlusion_texture = renderer.CreateTexture(occlusion, data);
    plaster.occlusion_uv_set = 1;

    // Cubes in one draw call; each instance's brightness multiplies the material's color.
    poligon::Material moss;
    moss.color = {0.35f, 0.55f, 0.25f, 1.0f};
    glm::mat4 cubes[6];
    for (int i = 0; i < 6; ++i) {
        cubes[i] = glm::translate(glm::mat4(1.0f), {-1.75f + 0.7f * static_cast<float>(i), 0.25f, 1.2f}) *
                   glm::scale(glm::mat4(1.0f), glm::vec3(0.5f));
        poligon::SetInstanceBrightness(cubes[i], 0.5f + 0.1f * static_cast<float>(i));
    }

    poligon::Camera camera;
    camera.position = {0.0f, 1.6f, 6.0f};
    camera.target = {0.0f, 1.2f, 0.0f};
    // Mostly ambient light, which is what occlusion darkens.
    poligon::DirectionalLight light;
    light.direction = {-0.3f, -1.0f, -0.6f};
    light.color = {0.6f, 0.58f, 0.55f, 1.0f};
    light.ambient = {0.6f, 0.65f, 0.75f, 1.0f};

    renderer.BeginFrame(camera, light);
    const glm::mat4 identity(1.0f);
    renderer.DrawMesh(cube, glm::dvec3(0.0), glm::translate(identity, {0.0f, -0.5f, 0.0f}) * glm::scale(identity, {10.0f, 1.0f, 10.0f}),
                      poligon::Color{0.4f, 0.4f, 0.4f, 1.0f});
    const glm::mat4 half_width = glm::scale(identity, {0.5f, 1.0f, 1.0f});
    renderer.DrawMesh(wall, glm::dvec3(0.0), glm::translate(identity, {-1.1f, 0.0f, 0.0f}) * half_width, plaster);
    poligon::Material plaster_in_sun = plaster;
    plaster_in_sun.occlusion_direct = 1.0f;
    renderer.DrawMesh(wall, glm::dvec3(0.0), glm::translate(identity, {1.1f, 0.0f, 0.0f}) * half_width, plaster_in_sun);
    renderer.DrawMeshInstances(cube, moss, glm::dvec3(0.0), cubes, 6);
    renderer.EndFrame();

    if (!renderer.SaveFrameToPng(argv[1])) {
        std::fprintf(stderr, "cannot write %s\n", argv[1]);
        return 1;
    }
    std::printf("saved %s\n", argv[1]);
    return 0;
}
