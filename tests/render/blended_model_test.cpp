// Checks blended materials coming from model files: glTF's BLEND imports, cooks (BC3, format 5)
// and draws through DrawModel and Vegetation. A pane in front of a wall lets through the share
// its alpha says, from the base color factor and the texture; two panes mix farthest first
// whatever the order of the calls; a pane behind the wall is not seen; the asset list's
// blend_as_cutout cuts instead; a Vegetation plant's pane goes one by one while its solid part
// stays instanced, fades by alpha and casts no shadow; an impostor leaves the pane out; water
// hides what is under it; a render target, multisampling and temporal anti-aliasing all show
// the pane. An older model file still loads, and ground cover refuses a blended material.
// Usage: blended_model_test d3d12|vulkan OUTPUT_DIRECTORY
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "poligon/assets/assets.h"
#include "poligon/assets/cooking.h"
#include "poligon/assets/model.h"
#include "poligon/assets/model_import.h"
#include "poligon/core/binary_io.h"
#include "poligon/render/renderer.h"
#include "poligon/world/ground_cover.h"
#include "poligon/world/height_map.h"
#include "poligon/world/terrain.h"
#include "poligon/world/vegetation.h"
#include "test_support.h"

namespace {

namespace fs = std::filesystem;

constexpr int kSize = 256;

void WriteText(const fs::path& path, const std::string& text) {
    std::ofstream file(path, std::ios::binary);
    file << text;
}

std::string Base64(const std::vector<unsigned char>& bytes) {
    static const char* digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string text;
    for (size_t i = 0; i < bytes.size(); i += 3) {
        const unsigned value = (bytes[i] << 16) | ((i + 1 < bytes.size() ? bytes[i + 1] : 0) << 8) |
                               (i + 2 < bytes.size() ? bytes[i + 2] : 0);
        text += digits[(value >> 18) & 63];
        text += digits[(value >> 12) & 63];
        text += i + 1 < bytes.size() ? digits[(value >> 6) & 63] : '=';
        text += i + 2 < bytes.size() ? digits[value & 63] : '=';
    }
    return text;
}

// One 2 x 2 m double-sided square facing +z, with one material given as glTF text.
void WriteSquare(const fs::path& path, const std::string& material, const std::string& image) {
    const float positions[12] = {-1, -1, 0, 1, -1, 0, 1, 1, 0, -1, 1, 0};
    const float normals[12] = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
    const float uv[8] = {0, 1, 1, 1, 1, 0, 0, 0};
    const unsigned short indices[6] = {0, 1, 2, 0, 2, 3};
    std::vector<unsigned char> buffer(140, 0);
    std::memcpy(buffer.data(), positions, 48);
    std::memcpy(buffer.data() + 48, normals, 48);
    std::memcpy(buffer.data() + 96, uv, 32);
    std::memcpy(buffer.data() + 128, indices, 12);
    const std::string images = image.empty() ? "" : ",\"textures\":[{\"source\":0}],\"images\":[{\"uri\":\"" + image + "\"}]";
    WriteText(path, "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"name\":\"Square\",\"mesh\":0}],"
                    "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2},\"indices\":3,\"material\":0}]}],"
                    "\"materials\":[" + material + "]" + images +
                        ",\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\",\"min\":[-1,-1,0],"
                        "\"max\":[1,1,0]},{\"bufferView\":1,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\"},"
                        "{\"bufferView\":2,\"componentType\":5126,\"count\":4,\"type\":\"VEC2\"},"
                        "{\"bufferView\":3,\"componentType\":5123,\"count\":6,\"type\":\"SCALAR\"}],"
                        "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":48},{\"buffer\":0,\"byteOffset\":48,\"byteLength\":48},"
                        "{\"buffer\":0,\"byteOffset\":96,\"byteLength\":32},{\"buffer\":0,\"byteOffset\":128,\"byteLength\":12}],"
                        "\"buffers\":[{\"byteLength\":140,\"uri\":\"data:application/octet-stream;base64," +
                        Base64(buffer) + "\"}]}");
}

std::string MaterialText(const std::string& name, const std::string& factor, const std::string& mode, bool textured) {
    return "{\"name\":\"" + name + "\",\"alphaMode\":\"" + mode + "\",\"doubleSided\":true,\"pbrMetallicRoughness\":{\"baseColorFactor\":[" +
           factor + "],\"metallicFactor\":0,\"roughnessFactor\":1" + (textured ? ",\"baseColorTexture\":{\"index\":0}" : "") + "}}";
}

// A model file as format 4 wrote it: one square whose material was BLEND, cut out at 0.5.
void WriteVersion4Model(const fs::path& path) {
    const std::vector<poligon::MeshVertex> vertices(4);
    const std::vector<std::uint32_t> indices = {0, 1, 2, 0, 2, 3};
    poligon::BinaryWriter writer;
    const std::string header = "poligon-model 4\n";
    writer.data.insert(writer.data.end(), header.begin(), header.end());
    writer.Raw(std::uint32_t{1});  // materials
    writer.String("OldGlass");
    writer.Raw(poligon::Color{1.0f, 0.0f, 0.0f, 0.5f});
    writer.Raw(0.5f);              // alpha cutoff
    writer.Raw(std::uint8_t{1});   // double-sided
    writer.Raw(0.0f);              // metallic
    writer.Raw(1.0f);              // roughness
    writer.Raw(std::uint8_t{0});   // occlusion in ORM
    writer.Raw(std::uint8_t{0});   // occlusion uv set
    writer.Raw(poligon::Color{0.0f, 0.0f, 0.0f, 1.0f});
    writer.Raw(1.0f);              // emissive strength
    writer.Raw(0.0f);              // occlusion_direct
    writer.Raw(std::uint32_t{1});  // meshes
    writer.String("Square");
    writer.Raw(std::int32_t{0});
    writer.Array(vertices);
    writer.Array(indices);
    writer.Array(std::vector<poligon::SkinVertex>{});
    writer.Raw(std::uint32_t{1});  // instances
    writer.String("Square");
    writer.Raw(std::int32_t{0});
    writer.Raw(glm::mat4(1.0f));
    writer.Raw(std::uint32_t{0});  // joints
    writer.Raw(glm::vec3(-1, -1, 0));
    writer.Raw(glm::vec3(1, 1, 0));
    writer.Array(std::vector<std::uint8_t>{});  // animation archive
    for (int slot = 0; slot < 5; ++slot) {
        writer.Raw(std::uint8_t{0});  // no image
    }
    writer.Raw(std::uint32_t{0});  // simpler levels
    writer.Raw(std::uint8_t{0});   // no impostor
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(writer.data.data()), static_cast<std::streamsize>(writer.data.size()));
}

const std::uint8_t* PixelAt(const poligon::Image& image, int x, int y) {
    return &image.pixels[static_cast<size_t>(y * image.width + x) * 4];
}

int ToScreen(float linear) {
    const float v = linear <= 0.0031308f ? linear * 12.92f : 1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f;
    return static_cast<int>(v * 255.0f + 0.5f);
}

poligon::Material FirstMaterial(const poligon::LoadedModel& loaded) {
    return loaded.render.materials[static_cast<size_t>(loaded.render.mesh_material_index[0])];
}

// A plane standing up and facing the camera (+z), `size` meters wide.
poligon::Transform Standing(double x, double y, double z, float size) {
    return poligon::Transform({x, y, z}, glm::angleAxis(glm::radians(90.0f), glm::vec3(1.0f, 0.0f, 0.0f)), glm::vec3(size));
}

} // namespace

int main(int argc, char** argv) {
    using test::Expect;

    if (argc == 2 && std::strcmp(argv[1], "ground-cover") == 0) {
        // Run by this test itself: must end with a fatal error.
        poligon::RendererConfig config;
        config.width = 16;
        config.height = 16;
        config.headless = true;
        poligon::Renderer renderer(config);
        const poligon::HeightMap map = poligon::MakeNoiseHeightMap(65, 65, 1.0f, 1u, 20.0f, 1.0f);
        poligon::TerrainConfig terrain_config;
        poligon::Terrain terrain(renderer, map, terrain_config);
        poligon::GroundCover cover(terrain, 20.0f, 8.0f);
        poligon::GroundCoverLayer layer;
        poligon::VegetationLevel level;
        poligon::VegetationPart part;
        part.material.blend = poligon::BlendMode::Blend;
        level.parts.push_back(part);
        level.max_distance = 10.0f;
        layer.species.levels.push_back(level);
        cover.AddLayer(layer);
        return 0;
    }

    poligon::GraphicsBackend backend = poligon::GraphicsBackend::Default;
    if (argc == 3 && std::strcmp(argv[1], "d3d12") == 0) {
        backend = poligon::GraphicsBackend::Direct3D12;
    } else if (argc == 3 && std::strcmp(argv[1], "vulkan") == 0) {
        backend = poligon::GraphicsBackend::Vulkan;
    } else {
        std::printf("usage: blended_model_test d3d12|vulkan OUTPUT_DIRECTORY\n");
        return 2;
    }
    const fs::path root = fs::path(argv[2]) / (std::string("blended_model_test_") + argv[1]);
    const fs::path source = root / "source";
    const fs::path cooked = root / "cooked";
    std::error_code ignored;
    fs::remove_all(root, ignored);
    fs::create_directories(source);
    fs::create_directories(cooked / "old");
    std::string error;

    // --- Import and cooking ---
    // White with alpha 128: with the factor's alpha 0.5, a quarter. The cut image: alpha 0 on
    // the left half, 255 on the right.
    poligon::Image half_alpha = poligon::MakeSolidImage(16, 16, 255, 0, 0);
    for (size_t i = 3; i < half_alpha.pixels.size(); i += 4) {
        half_alpha.pixels[i] = 128;
    }
    poligon::SaveImageToPng((source / "half.png").string().c_str(), half_alpha);
    poligon::Image cut = poligon::MakeSolidImage(16, 16, 0, 255, 0);
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 8; ++x) {
            cut.pixels[static_cast<size_t>(y * 16 + x) * 4 + 3] = 0;
        }
    }
    poligon::SaveImageToPng((source / "cut.png").string().c_str(), cut);
    WriteSquare(source / "red.gltf", MaterialText("Red", "1,0,0,0.5", "BLEND", false), "");
    WriteSquare(source / "blue.gltf", MaterialText("Blue", "0,0,1,0.5", "BLEND", false), "");
    WriteSquare(source / "textured.gltf", MaterialText("Textured", "1,1,1,0.5", "BLEND", true), "half.png");
    WriteSquare(source / "leaf.gltf", MaterialText("Leaf With Space", "1,1,1,1", "BLEND", true), "cut.png");
    WriteSquare(source / "solid.gltf", MaterialText("Solid", "0.2,0.2,0.2,1", "OPAQUE", false), "");

    poligon::Model imported;
    Expect(poligon::LoadModelFromFile((source / "textured.gltf").string().c_str(), imported, error), "a glTF with BLEND loads");
    Expect(imported.materials[0].blend && imported.materials[0].alpha_cutoff == 0.0f, "BLEND imports as blend, with no cutoff");
    Expect(imported.materials[0].base_color.a == 0.5f, "the factor's alpha is kept");

    const std::string list_text =
        "poligon-assets 1\n\nmodel test/red\nsource red.gltf\n\nmodel test/blue\nsource blue.gltf\n\nmodel test/textured\nsource textured.gltf\n\n"
        "model test/leaf\nsource leaf.gltf\nblend_as_cutout Leaf With Space\n\nmodel test/solid\nsource solid.gltf\n";
    WriteText(root / "assets.txt", list_text);
    poligon::AssetList list;
    Expect(poligon::LoadAssetList((root / "assets.txt").string().c_str(), list, error), "the asset list with blend_as_cutout loads");
    const poligon::CookReport report =
        poligon::CookAssets(list, (root / "assets.txt").string().c_str(), source.string().c_str(), cooked.string().c_str());
    Expect(report.cooked == 5 && report.errors.empty(), "the models are cooked");
    Expect(report.blended_materials.size() == 3 && report.blended_materials[0] == "test/red: Red", "the report lists the blended materials");
    WriteVersion4Model(cooked / "old" / "glass.pmodel");

    // A name the model does not have is an error, not nothing.
    WriteText(root / "wrong.txt", "poligon-assets 1\n\nmodel test/wrong\nsource red.gltf\nblend_as_cutout Rde\n");
    poligon::AssetList wrong;
    Expect(poligon::LoadAssetList((root / "wrong.txt").string().c_str(), wrong, error), "the list loads");
    const poligon::CookReport wrong_report =
        poligon::CookAssets(wrong, (root / "wrong.txt").string().c_str(), source.string().c_str(), cooked.string().c_str());
    Expect(wrong_report.errors.size() == 1 && wrong_report.errors[0].find("Rde") != std::string::npos, "blend_as_cutout with an unknown material fails");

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
    poligon::Material wall;
    wall.roughness = 1.0f;
    poligon::Camera camera;
    camera.position = {0.0, 0.0, 5.0};
    camera.target = {0.0, 0.0, 0.0};
    poligon::Image picture;

    // --- Multisampling and temporal anti-aliasing: the same tint ---
    {
        poligon::RendererConfig smooth = config;
        smooth.msaa_samples = 4;
        smooth.post.temporal_aa = true;
        poligon::Renderer smooth_renderer(smooth);
        const poligon::MeshHandle second_plane = smooth_renderer.CreatePlaneMesh();
        poligon::Material pane_material = wall;
        pane_material.color = {1.0f, 0.0f, 0.0f, 0.5f};
        pane_material.blend = poligon::BlendMode::Blend;
        for (int frame = 0; frame < 12; ++frame) {
            smooth_renderer.BeginFrame(camera, light, environment);
            smooth_renderer.DrawMesh(second_plane, Standing(0.0, 0.0, -2.0, 20.0f), wall);
            smooth_renderer.DrawMesh(second_plane, Standing(0.0, 0.0, 0.0, 2.0f), pane_material);
            smooth_renderer.EndFrame();
        }
        smooth_renderer.CaptureFrame(picture);
        const std::uint8_t* middle = PixelAt(picture, 128, 128);
        std::printf("  with MSAA and TAA %d %d %d\n", middle[0], middle[1], middle[2]);
        Expect(middle[0] > 245 && std::abs(middle[1] - ToScreen(0.5f)) <= 8, "with multisampling and temporal anti-aliasing the pane tints the same");
    }

    poligon::Renderer renderer(config);
    const poligon::MeshHandle plane = renderer.CreatePlaneMesh();
    const poligon::MeshHandle cube = renderer.CreateCubeMesh();

    poligon::AssetLibrary library;
    Expect(library.Open(cooked.string().c_str(), error), "the cooked folder opens");
    const poligon::LoadedModel* red = library.LoadModel(renderer, "test/red", error);
    const poligon::LoadedModel* blue = library.LoadModel(renderer, "test/blue", error);
    const poligon::LoadedModel* textured = library.LoadModel(renderer, "test/textured", error);
    const poligon::LoadedModel* leaf = library.LoadModel(renderer, "test/leaf", error);
    const poligon::LoadedModel* solid = library.LoadModel(renderer, "test/solid", error);
    const poligon::LoadedModel* old = library.LoadModel(renderer, "old/glass", error);
    Expect(red != nullptr && blue != nullptr && textured != nullptr && leaf != nullptr && solid != nullptr, "the cooked models load");
    Expect(old != nullptr, "a format 4 model file still loads");
    if (red == nullptr || blue == nullptr || textured == nullptr || leaf == nullptr || solid == nullptr || old == nullptr) {
        return test::ExitCode();
    }
    Expect(FirstMaterial(*red).blend == poligon::BlendMode::Blend && FirstMaterial(*red).alpha_cutoff == 0.0f, "the cooked material blends");
    Expect(FirstMaterial(*red).color.a == 0.5f, "and keeps its alpha");
    Expect(FirstMaterial(*leaf).blend == poligon::BlendMode::Opaque && FirstMaterial(*leaf).alpha_cutoff == 0.5f,
           "blend_as_cutout cooks a cut-out at 0.5");
    Expect(FirstMaterial(*old).blend == poligon::BlendMode::Opaque && FirstMaterial(*old).alpha_cutoff == 0.5f,
           "the old file's material stays the cut-out it was cooked as");

    // --- Through DrawModel: alpha from the factor and the texture ---
    renderer.BeginFrame(camera, light, environment);
    renderer.DrawMesh(plane, Standing(0.0, 0.0, -2.0, 20.0f), wall);
    poligon::DrawModel(renderer, red->render, poligon::Transform({-1.2, 0.0, 0.0}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(0.5f)));
    poligon::DrawModel(renderer, textured->render, poligon::Transform({1.2, 0.0, 0.0}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(0.5f)));
    renderer.EndFrame();
    Expect(renderer.GetFrameStats().meshes_drawn == 3, "the wall and two panes are drawn");
    renderer.CaptureFrame(picture);
    const std::uint8_t* wall_pixel = PixelAt(picture, 128, 30);
    const std::uint8_t* red_pixel = PixelAt(picture, 75, 128);
    const std::uint8_t* textured_pixel = PixelAt(picture, 180, 128);
    std::printf("  wall %d %d %d, factor 0.5: %d %d %d, factor 0.5 and texture 0.5: %d %d %d\n", wall_pixel[0], wall_pixel[1], wall_pixel[2],
                red_pixel[0], red_pixel[1], red_pixel[2], textured_pixel[0], textured_pixel[1], textured_pixel[2]);
    // Half red over white: 0.5 of green gets through. A quarter: 0.75.
    Expect(red_pixel[0] > 245 && std::abs(red_pixel[1] - ToScreen(0.5f)) <= 6, "a glTF pane of alpha 0.5 lets half of what is behind through");
    Expect(textured_pixel[0] > 245 && std::abs(textured_pixel[1] - ToScreen(0.75f)) <= 6,
           "the factor's alpha and the texture's multiply: a quarter of the pane");

    // --- Two panes: the order of the calls does not matter; a pane behind the wall is hidden ---
    const auto two_panes = [&](bool red_first, poligon::Image& result) {
        const poligon::Transform far_pane({0.0, 0.0, 0.0}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f));
        const poligon::Transform near_pane({0.0, 0.0, 1.0}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f));
        renderer.BeginFrame(camera, light, environment);
        if (red_first) {
            poligon::DrawModel(renderer, red->render, far_pane);
        } else {
            poligon::DrawModel(renderer, blue->render, near_pane);
        }
        renderer.DrawMesh(plane, Standing(0.0, 0.0, -2.0, 20.0f), wall);
        // Behind the wall: never seen.
        poligon::DrawModel(renderer, red->render, poligon::Transform({-1.0, 0.0, -3.0}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(4.0f)));
        if (red_first) {
            poligon::DrawModel(renderer, blue->render, near_pane);
        } else {
            poligon::DrawModel(renderer, red->render, far_pane);
        }
        renderer.EndFrame();
        renderer.CaptureFrame(result);
    };
    poligon::Image first;
    poligon::Image second;
    two_panes(true, first);
    two_panes(false, second);
    const std::uint8_t* overlap = PixelAt(first, 128, 128);
    std::printf("  blue over red: %d %d %d\n", overlap[0], overlap[1], overlap[2]);
    Expect(std::abs(overlap[0] - ToScreen(0.5f)) <= 6 && std::abs(overlap[1] - ToScreen(0.25f)) <= 6 && std::abs(overlap[2] - ToScreen(0.75f)) <= 6,
           "two panes mix farthest first");
    Expect(first.pixels == second.pixels, "whatever the order of the calls: the same picture");
    const std::uint8_t* around = PixelAt(first, 10, 128);
    Expect(around[0] > 245 && around[1] > 245 && around[2] > 245, "a pane behind the wall is not seen");

    // --- blend_as_cutout: the left half of the square is cut away, the right half solid ---
    renderer.BeginFrame(camera, light, environment);
    renderer.DrawMesh(plane, Standing(0.0, 0.0, -2.0, 20.0f), wall);
    poligon::DrawModel(renderer, leaf->render, poligon::Transform({0.0, 0.0, 0.0}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f)));
    renderer.EndFrame();
    renderer.CaptureFrame(picture);
    const std::uint8_t* cut_away = PixelAt(picture, 90, 128);
    const std::uint8_t* kept = PixelAt(picture, 165, 128);
    Expect(cut_away[0] > 245 && cut_away[1] > 245 && kept[0] < 40 && kept[1] > 200, "a leaf forced to cut out is cut, not blended");

    // --- Vegetation: the solid part instanced, the pane plant by plant ---
    // A plant: a dark post (instanced) and a pane on it. Level 0 has both up to 40 m, level 1
    // only the post up to 100 m: past level 0 the pane is gone, with a fade of alpha before it.
    poligon::VegetationPart post;
    post.mesh = cube;
    post.material = wall;
    post.material.color = {0.1f, 0.1f, 0.1f, 1.0f};
    post.local = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -1.3f, 0.0f)) * glm::scale(glm::mat4(1.0f), glm::vec3(0.2f, 0.4f, 0.2f));
    poligon::VegetationPart pane;
    pane.mesh = red->render.meshes[0];
    pane.material = FirstMaterial(*red);
    pane.local = glm::scale(glm::mat4(1.0f), glm::vec3(0.5f));
    poligon::VegetationSpecies species;
    poligon::VegetationLevel near_level;
    near_level.parts = {post, pane};
    near_level.max_distance = 40.0f;
    poligon::VegetationLevel far_level;
    far_level.parts = {post};
    far_level.max_distance = 100.0f;
    species.levels = {near_level, far_level};
    species.shadow_distance = 100.0f;
    species.fade_width = 0.25f;  // from 30 m to 40 m
    poligon::Vegetation vegetation;
    const int plant = vegetation.AddSpecies(species);
    vegetation.AddInstance(plant, poligon::Transform({-1.2, 0.0, 0.0}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f)));
    vegetation.AddInstance(plant, poligon::Transform({1.2, 0.0, 0.0}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f)), 0.5f);
    renderer.BeginFrame(camera, light, environment);
    renderer.DrawMesh(plane, Standing(0.0, 0.0, -2.0, 20.0f), wall);
    vegetation.Draw(renderer, camera);
    renderer.EndFrame();
    renderer.CaptureFrame(picture);
    const poligon::VegetationStats plain_stats = vegetation.GetStats();
    const std::uint8_t* first_plant = PixelAt(picture, 75, 128);
    const std::uint8_t* darker_plant = PixelAt(picture, 180, 128);
    const std::uint8_t* post_pixel = PixelAt(picture, 75, 185);
    std::printf("  plants: pane %d %d %d, darker pane %d %d %d, post %d %d %d; %d batches, %d blended parts\n", first_plant[0], first_plant[1],
                first_plant[2], darker_plant[0], darker_plant[1], darker_plant[2], post_pixel[0], post_pixel[1], post_pixel[2], plain_stats.batches,
                plain_stats.blended_parts);
    Expect(std::abs(first_plant[1] - ToScreen(0.5f)) <= 6 && first_plant[0] > 245, "a plant's pane tints what is behind it by its alpha");
    Expect(std::abs(darker_plant[0] - ToScreen(0.75f)) <= 8, "and takes the plant's brightness");
    Expect(post_pixel[0] < 100, "the solid part is drawn too");
    Expect(plain_stats.blended_parts == 2, "each plant's pane is drawn by itself");
    // One instanced batch for the view and one for shadows at most; the panes are not in them.
    Expect(plain_stats.batches <= 2, "the solid part stays one instanced batch");

    // Fading between levels: the pane's alpha falls with the fade; past the level it is gone.
    const auto pane_at = [&](double distance) {
        poligon::Camera far_camera;
        far_camera.position = {0.0, 0.0, distance};
        far_camera.target = {0.0, 0.0, 0.0};
        far_camera.vertical_fov_degrees = 8.0f;
        poligon::Vegetation row;
        const int kind = row.AddSpecies(species);
        row.AddInstance(kind, poligon::Transform({0.0, 0.0, 0.0}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(2.0f)));
        renderer.BeginFrame(far_camera, light, environment);
        renderer.DrawMesh(plane, Standing(0.0, 0.0, -2.0, 60.0f), wall);
        row.Draw(renderer, far_camera);
        renderer.EndFrame();
        renderer.CaptureFrame(picture);
        return static_cast<int>(PixelAt(picture, 128, 128)[1]);
    };
    const int whole = pane_at(25.0);
    const int half_faded = pane_at(35.0);
    const int gone = pane_at(45.0);
    std::printf("  green through the pane at 25 m %d, 35 m (half faded) %d, 45 m %d\n", whole, half_faded, gone);
    Expect(std::abs(whole - ToScreen(0.5f)) <= 6, "before the fade the pane is whole");
    Expect(std::abs(half_faded - ToScreen(0.75f)) <= 8, "half way through the fade it has half its alpha");
    Expect(gone > 245, "past its level it is not drawn");

    // --- No shadow: a pane over a floor in sunlight, and a solid square beside it ---
    {
        poligon::DirectionalLight sun;
        sun.direction = {0.02f, -1.0f, 0.01f};
        sun.color = {0.5f, 0.5f, 0.5f, 1.0f};
        sun.ambient = {0.2f, 0.2f, 0.2f, 1.0f};
        poligon::Environment shadowed;
        shadowed.shadows = true;
        shadowed.ambient_occlusion = true;
        poligon::Material floor;
        floor.color = {0.5f, 0.5f, 0.5f, 1.0f};
        floor.roughness = 1.0f;
        const poligon::Transform lying({-1.5, 1.0, 0.0}, glm::angleAxis(glm::radians(-90.0f), glm::vec3(1.0f, 0.0f, 0.0f)), glm::vec3(1.0f));
        const poligon::Transform lying_solid({1.5, 1.0, 0.0}, glm::angleAxis(glm::radians(-90.0f), glm::vec3(1.0f, 0.0f, 0.0f)), glm::vec3(1.0f));
        // Seen at a slant, so that the floor under each square shows past the square.
        poligon::Camera slant;
        slant.position = {0.0, 9.0, 9.0};
        slant.target = {0.0, 0.0, 0.0};
        const auto draw = [&](bool with_panes, poligon::Image& result) {
            for (int frame = 0; frame < 2; ++frame) {
                renderer.BeginFrame(slant, sun, shadowed);
                renderer.DrawMesh(plane, poligon::Transform({0.0, 0.0, 0.0}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(30.0f)), floor);
                if (with_panes) {
                    poligon::DrawModel(renderer, blue->render, lying);
                    poligon::DrawModel(renderer, solid->render, lying_solid);
                }
                renderer.EndFrame();
            }
            renderer.CaptureFrame(result);
        };
        poligon::Image bare;
        poligon::Image panes;
        draw(false, bare);
        draw(true, panes);
        // Where the floor under each square falls in the picture: found by projection.
        const glm::mat4 view = glm::lookAt(glm::vec3(slant.position), glm::vec3(slant.target), glm::vec3(0.0f, 1.0f, 0.0f));
        const glm::mat4 projection = glm::perspective(glm::radians(slant.vertical_fov_degrees), 1.0f, 0.1f, 100.0f);
        const auto screen = [&](glm::vec3 point, int& x, int& y) {
            const glm::vec4 clip = projection * view * glm::vec4(point, 1.0f);
            x = static_cast<int>((clip.x / clip.w * 0.5f + 0.5f) * kSize);
            y = static_cast<int>((0.5f - clip.y / clip.w * 0.5f) * kSize);
        };
        int glass_x = 0;
        int glass_y = 0;
        int solid_x = 0;
        int solid_y = 0;
        // The sun is nearly overhead: these points lie under the squares, and the camera sees
        // them past the squares' near edges.
        screen({-1.5f, 0.0f, 0.8f}, glass_x, glass_y);
        screen({1.5f, 0.0f, 0.8f}, solid_x, solid_y);
        const int under_glass = PixelAt(panes, glass_x, glass_y)[1];
        const int bare_glass = PixelAt(bare, glass_x, glass_y)[1];
        const int under_solid = PixelAt(panes, solid_x, solid_y)[1];
        const int bare_solid = PixelAt(bare, solid_x, solid_y)[1];
        std::printf("  floor under glass %d (bare %d), under the solid square %d (bare %d)\n", under_glass, bare_glass, under_solid, bare_solid);
        Expect(under_solid < bare_solid - 30, "a solid square casts a shadow, so the place is in it");
        Expect(std::abs(under_glass - bare_glass) <= 2, "a pane casts none: the floor under it is as bright as with no pane");
    }

    // --- An impostor leaves the pane out ---
    {
        poligon::ImpostorPart parts[2];
        parts[0].mesh = solid->render.meshes[0];
        parts[0].material = FirstMaterial(*solid);
        parts[0].transform = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -0.75f, 0.0f)) * glm::scale(glm::mat4(1.0f), glm::vec3(1.0f, 0.25f, 1.0f));
        parts[1].mesh = red->render.meshes[0];
        parts[1].material = FirstMaterial(*red);
        parts[1].transform = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.25f, 0.0f)) * glm::scale(glm::mat4(1.0f), glm::vec3(1.0f, 0.75f, 1.0f));
        poligon::Impostor with_pane;
        poligon::Impostor without_pane;
        renderer.BakeImpostor(parts, 2, 4, 32, with_pane);
        // The same box, the pane's part gone: a blended part only counts for the box.
        poligon::ImpostorPart invisible = parts[1];
        invisible.material.color.a = 0.0f;
        invisible.material.alpha_cutoff = 2.0f;
        invisible.material.blend = poligon::BlendMode::Cutout;
        poligon::ImpostorPart cut_parts[2] = {parts[0], invisible};
        renderer.BakeImpostor(cut_parts, 2, 4, 32, without_pane);
        Expect(with_pane.color.pixels == without_pane.color.pixels, "an impostor's pictures do not hold the blended part");
    }

    // --- Water: what lies under the surface is hidden, what stands over it is seen ---
    {
        poligon::Camera shore;
        shore.position = {0.0, 2.0, 8.0};
        shore.target = {0.0, 0.0, 0.0};
        poligon::WaterMaterial water;
        water.wave_strength = 0.0f;
        const glm::mat4 flat = glm::scale(glm::mat4(1.0f), glm::vec3(200.0f, 1.0f, 200.0f));
        const auto draw = [&](bool with_pane, poligon::Image& result) {
            renderer.BeginFrame(shore, light, environment);
            renderer.DrawMesh(plane, Standing(0.0, 0.0, -6.0, 60.0f), wall);
            renderer.DrawWater(plane, glm::dvec3(0.0), flat, water);
            if (with_pane) {
                // A sheet of falling water through the surface: half over it, half under.
                poligon::Material sheet = FirstMaterial(*red);
                renderer.DrawMesh(red->render.meshes[0], poligon::Transform({0.0, 0.0, 0.0}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.5f)), sheet);
            }
            renderer.EndFrame();
            renderer.CaptureFrame(result);
        };
        poligon::Image without;
        poligon::Image with;
        draw(false, without);
        draw(true, with);
        // Project the pane's middle above and below the surface.
        const glm::mat4 view = glm::lookAt(glm::vec3(shore.position), glm::vec3(shore.target), glm::vec3(0.0f, 1.0f, 0.0f));
        const glm::mat4 projection = glm::perspective(glm::radians(shore.vertical_fov_degrees), 1.0f, 0.1f, 100.0f);
        const auto row_of = [&](float height) {
            const glm::vec4 clip = projection * view * glm::vec4(0.0f, height, 0.0f, 1.0f);
            return static_cast<int>((0.5f - clip.y / clip.w * 0.5f) * kSize);
        };
        const int over_row = row_of(0.8f);
        const int under_row = row_of(-0.8f);
        const std::uint8_t* over_with = PixelAt(with, 128, over_row);
        const std::uint8_t* over_without = PixelAt(without, 128, over_row);
        const std::uint8_t* under_with = PixelAt(with, 128, under_row);
        const std::uint8_t* under_without = PixelAt(without, 128, under_row);
        std::printf("  over the water %d %d %d (no pane %d %d %d), under it %d %d %d (no pane %d %d %d)\n", over_with[0], over_with[1], over_with[2],
                    over_without[0], over_without[1], over_without[2], under_with[0], under_with[1], under_with[2], under_without[0], under_without[1],
                    under_without[2]);
        Expect(over_with[1] < over_without[1] - 30, "over the water the sheet is seen");
        Expect(std::abs(under_with[0] - under_without[0]) <= 1 && std::abs(under_with[1] - under_without[1]) <= 1 &&
                   std::abs(under_with[2] - under_without[2]) <= 1,
               "under the surface it is hidden: not drawn over the water");
    }

    // --- A render target shows the pane like the window ---
    {
        poligon::RenderTargetHandle target = renderer.CreateRenderTarget(128, 128);
        poligon::Material screen;
        screen.texture = renderer.GetRenderTargetTexture(target);
        screen.roughness = 1.0f;
        renderer.BeginFrame(camera, light, environment, target);
        renderer.DrawMesh(plane, Standing(0.0, 0.0, -2.0, 20.0f), wall);
        renderer.DrawMesh(red->render.meshes[0], poligon::Transform({0.0, 0.0, 0.0}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f)), FirstMaterial(*red));
        renderer.EndFrame();
        renderer.BeginFrame(camera, light, environment);
        renderer.DrawMesh(plane, Standing(0.0, 0.0, 0.0, 4.0f), screen);
        renderer.EndFrame();
        renderer.CaptureFrame(picture);
        const std::uint8_t* middle = PixelAt(picture, 128, 128);
        std::printf("  through a render target %d %d %d\n", middle[0], middle[1], middle[2]);
        Expect(middle[0] > 245 && std::abs(middle[1] - ToScreen(0.5f)) <= 8, "in a render target the pane tints as in the window");
        renderer.DestroyRenderTarget(target);
    }

    // --- Ground cover refuses a blended material, with a message ---
    {
        const std::string command = "\"\"" + std::string(argv[0]) + "\" ground-cover 2>&1\"";
        const int result = std::system(command.c_str());
        Expect(result != 0, "ground cover with a blended material is a fatal error");
    }
    return test::ExitCode();
}
