// Checks occlusion maps read with the second set of texture coordinates (glTF
// occlusionTexture.texCoord = 1): a glTF square whose occlusion map is dark in the middle
// imports with the map and uv set 1, keeps both through cooking, and lit by ambient light
// alone is drawn 75% darker in the middle than near its edge; the same map read with the
// first set (which covers only a white corner of it) leaves the middle bright. A version 2
// model file (from before uv1) still loads, with uv1 = uv. An impostor baked from the square
// holds the occlusion in its normal picture's alpha, spread past the outline.
// Usage: occlusion_map_test d3d12|vulkan OUTPUT_DIRECTORY
#include <cmath>
#include <cstdio>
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
#include "test_support.h"

namespace {

namespace fs = std::filesystem;

constexpr int kSize = 128;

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

// A 2 x 2 m square facing +z. TEXCOORD_1 spans the occlusion map; TEXCOORD_0 covers only its
// top-left tenth, which is white. The map is 16 x 16: 64 (a quarter) in the middle 8 x 8, 255 around.
void WriteOccludedSquare(const fs::path& directory, const std::string& image_name) {
    poligon::Image occlusion = poligon::MakeSolidImage(16, 16, 255, 255, 255);
    for (int y = 4; y < 12; ++y) {
        for (int x = 4; x < 12; ++x) {
            std::uint8_t* pixel = &occlusion.pixels[static_cast<size_t>(y * 16 + x) * 4];
            pixel[0] = pixel[1] = pixel[2] = 64;
        }
    }
    poligon::SaveImageToPng((directory / image_name).string().c_str(), occlusion);

    const float positions[12] = {-1, -1, 0, 1, -1, 0, 1, 1, 0, -1, 1, 0};
    const float normals[12] = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
    const float uv0[8] = {0.0f, 0.1f, 0.1f, 0.1f, 0.1f, 0.0f, 0.0f, 0.0f};
    const float uv1[8] = {0, 1, 1, 1, 1, 0, 0, 0};
    const unsigned short indices[6] = {0, 1, 2, 0, 2, 3};
    std::vector<unsigned char> buffer(172, 0);
    std::memcpy(buffer.data(), positions, 48);
    std::memcpy(buffer.data() + 48, normals, 48);
    std::memcpy(buffer.data() + 96, uv0, 32);
    std::memcpy(buffer.data() + 128, uv1, 32);
    std::memcpy(buffer.data() + 160, indices, 12);
    WriteText(directory / "occluded.gltf",
              "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"name\":\"Square\",\"mesh\":0}],"
              "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2,\"TEXCOORD_1\":3},"
              "\"indices\":4,\"material\":0}]}],"
              "\"materials\":[{\"name\":\"Occluded\",\"doubleSided\":true,\"pbrMetallicRoughness\":{\"baseColorFactor\":[1,1,1,1],"
              "\"metallicFactor\":0,\"roughnessFactor\":1},\"occlusionTexture\":{\"index\":0,\"texCoord\":1}}],"
              "\"textures\":[{\"source\":0}],\"images\":[{\"uri\":\"" +
                  image_name +
                  "\"}],"
                  "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\",\"min\":[-1,-1,0],"
                  "\"max\":[1,1,0]},{\"bufferView\":1,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\"},"
                  "{\"bufferView\":2,\"componentType\":5126,\"count\":4,\"type\":\"VEC2\"},"
                  "{\"bufferView\":3,\"componentType\":5126,\"count\":4,\"type\":\"VEC2\"},"
                  "{\"bufferView\":4,\"componentType\":5123,\"count\":6,\"type\":\"SCALAR\"}],"
                  "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":48},{\"buffer\":0,\"byteOffset\":48,\"byteLength\":48},"
                  "{\"buffer\":0,\"byteOffset\":96,\"byteLength\":32},{\"buffer\":0,\"byteOffset\":128,\"byteLength\":32},"
                  "{\"buffer\":0,\"byteOffset\":160,\"byteLength\":12}],"
                  "\"buffers\":[{\"byteLength\":172,\"uri\":\"data:application/octet-stream;base64," +
                  Base64(buffer) + "\"}]}");
}

// A model file as version 2 wrote it: one square, one material, 32-byte vertices without uv1.
void WriteVersion2Model(const fs::path& path) {
    struct OldVertex {
        glm::vec3 position;
        glm::vec3 normal;
        glm::vec2 uv;
    };
    const std::vector<OldVertex> vertices = {{{-1, -1, 0}, {0, 0, 1}, {0.0f, 1.0f}},
                                             {{1, -1, 0}, {0, 0, 1}, {1.0f, 1.0f}},
                                             {{1, 1, 0}, {0, 0, 1}, {1.0f, 0.0f}},
                                             {{-1, 1, 0}, {0, 0, 1}, {0.25f, 0.0f}}};
    const std::vector<std::uint32_t> indices = {0, 1, 2, 0, 2, 3};
    poligon::BinaryWriter writer;
    const std::string header = "poligon-model 2\n";
    writer.data.insert(writer.data.end(), header.begin(), header.end());
    writer.Raw(std::uint32_t{1});  // materials
    writer.String("Plain");
    writer.Raw(poligon::Color{1.0f, 1.0f, 1.0f, 1.0f});
    writer.Raw(0.0f);              // alpha cutoff
    writer.Raw(std::uint8_t{0});   // double-sided
    writer.Raw(0.0f);              // metallic
    writer.Raw(1.0f);              // roughness
    writer.Raw(std::uint8_t{0});   // occlusion in ORM
    writer.Raw(poligon::Color{0.0f, 0.0f, 0.0f, 1.0f});
    writer.Raw(1.0f);              // emissive strength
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
    for (int slot = 0; slot < 4; ++slot) {
        writer.Raw(std::uint8_t{0});  // no image
    }
    writer.Raw(std::uint32_t{0});  // simpler levels
    writer.Raw(std::uint8_t{0});   // no impostor
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(writer.data.data()), static_cast<std::streamsize>(writer.data.size()));
}

float ToLinear(std::uint8_t value) {
    const float v = static_cast<float>(value) / 255.0f;
    return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

const std::uint8_t* PixelAt(const poligon::Image& image, int x, int y) {
    return &image.pixels[static_cast<size_t>(y * image.width + x) * 4];
}

} // namespace

int main(int argc, char** argv) {
    using test::Expect;

    poligon::GraphicsBackend backend = poligon::GraphicsBackend::Default;
    if (argc == 3 && std::strcmp(argv[1], "d3d12") == 0) {
        backend = poligon::GraphicsBackend::Direct3D12;
    } else if (argc == 3 && std::strcmp(argv[1], "vulkan") == 0) {
        backend = poligon::GraphicsBackend::Vulkan;
    } else {
        std::printf("usage: occlusion_map_test d3d12|vulkan OUTPUT_DIRECTORY\n");
        return 2;
    }
    const fs::path root = fs::path(argv[2]) / (std::string("occlusion_map_test_") + argv[1]);
    const fs::path source = root / "source";
    const fs::path cooked = root / "cooked";
    std::error_code ignored;
    fs::remove_all(root, ignored);
    fs::create_directories(source);
    fs::create_directories(cooked / "old");
    std::string error;

    // --- Import ---
    WriteOccludedSquare(source, "occluded_ao.png");
    poligon::Model model;
    Expect(poligon::LoadModelFromFile((source / "occluded.gltf").string().c_str(), model, error), "the glTF square loads");
    const poligon::ModelMaterial& imported = model.materials[static_cast<size_t>(model.meshes[0].material_index)];
    std::printf("  imported: occlusion image %d x %d, uv set %d, in ORM %d\n", imported.occlusion_texture.width,
                imported.occlusion_texture.height, imported.occlusion_uv_set, imported.occlusion_in_orm ? 1 : 0);
    Expect(imported.occlusion_texture.width == 16 && !imported.occlusion_in_orm, "the occlusion map is imported as an image of its own");
    Expect(imported.occlusion_uv_set == 1, "the occlusion map reads the second texture coordinates");
    bool uv1_spans = false;
    for (const poligon::MeshVertex& vertex : model.meshes[0].vertices) {
        uv1_spans = uv1_spans || (vertex.uv1.x > 0.9f && vertex.uv.x < 0.2f);
    }
    Expect(uv1_spans, "the second texture coordinates are imported apart from the first");

    // --- Cooking keeps uv1, the map and its uv set ---
    WriteText(root / "assets.txt", "poligon-assets 1\n\nmodel test/occluded\nsource occluded.gltf\nocclusion_direct 0.5\n");
    poligon::AssetList list;
    Expect(poligon::LoadAssetList((root / "assets.txt").string().c_str(), list, error), "the asset list loads");
    const poligon::CookReport report =
        poligon::CookAssets(list, (root / "assets.txt").string().c_str(), source.string().c_str(), cooked.string().c_str());
    Expect(report.cooked == 1 && report.errors.empty(), "the square is cooked");
    WriteVersion2Model(cooked / "old" / "square.pmodel");

    poligon::RendererConfig config;
    config.width = kSize;
    config.height = kSize;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;
    config.post.tone_mapping = poligon::ToneMapping::None;
    poligon::Renderer renderer(config);

    poligon::AssetLibrary library;
    Expect(library.Open(cooked.string().c_str(), error), "the cooked folder opens");
    const poligon::LoadedModel* square = library.LoadModel(renderer, "test/occluded", error);
    Expect(square != nullptr, "the cooked square loads");
    if (square == nullptr) {
        return test::ExitCode();
    }
    Expect(square->render.materials[static_cast<size_t>(square->render.mesh_material_index[0])].occlusion_texture.id != 0 &&
               square->render.materials[static_cast<size_t>(square->render.mesh_material_index[0])].occlusion_uv_set == 1,
           "the cooked material keeps the occlusion map and its uv set");
    Expect(square->render.materials[static_cast<size_t>(square->render.mesh_material_index[0])].occlusion_direct == 0.5f,
           "the cooked material keeps the asset list's occlusion_direct");
    bool same_sets = square->model.meshes[0].vertices.size() == model.meshes[0].vertices.size();
    for (size_t i = 0; same_sets && i < model.meshes[0].vertices.size(); ++i) {
        same_sets = square->model.meshes[0].vertices[i].uv == model.meshes[0].vertices[i].uv &&
                    square->model.meshes[0].vertices[i].uv1 == model.meshes[0].vertices[i].uv1;
    }
    Expect(same_sets, "the cooked vertices keep both sets");

    const poligon::LoadedModel* old = library.LoadModel(renderer, "old/square", error);
    Expect(old != nullptr, "a version 2 model file still loads");
    if (old != nullptr) {
        bool repeated = old->model.meshes[0].vertices.size() == 4;
        for (const poligon::MeshVertex& vertex : old->model.meshes[0].vertices) {
            repeated = repeated && vertex.uv1 == vertex.uv;
        }
        Expect(repeated && old->model.meshes[0].vertices[3].uv.x == 0.25f, "its vertices get uv1 = uv");
    }

    // --- Drawing: ambient light only, so the picture is the occlusion ---
    poligon::DirectionalLight light;
    light.color = {0.0f, 0.0f, 0.0f, 1.0f};
    light.ambient = {1.0f, 1.0f, 1.0f, 1.0f};
    poligon::Environment environment;
    environment.shadows = false;
    poligon::Camera camera;
    camera.position = {0.0, 0.0, 3.0};
    camera.target = {0.0, 0.0, 0.0};
    // At 3 m with a 60 degree view the square spans pixels 27 to 101: the middle (64) lies in
    // the dark part of the map, pixel 36 (uv1 0.12) in the white rim.
    const auto middle_and_rim = [&](const poligon::RenderModel& drawn, float& middle, float& rim) {
        renderer.BeginFrame(camera, light, environment);
        poligon::DrawModel(renderer, drawn, poligon::Transform());
        renderer.EndFrame();
        poligon::Image picture;
        renderer.CaptureFrame(picture);
        middle = ToLinear(PixelAt(picture, 64, 64)[1]);
        rim = ToLinear(PixelAt(picture, 36, 64)[1]);
    };
    float middle = 0.0f;
    float rim = 0.0f;
    middle_and_rim(square->render, middle, rim);
    std::printf("  second set: middle %.3f, rim %.3f\n", middle, rim);
    Expect(rim > 0.9f, "the rim, open in the map, gets the full ambient light");
    Expect(std::fabs(middle / rim - 0.25f) < 0.06f, "the middle is 75% darker, as the map says (within 6 points)");

    poligon::RenderModel first_set = square->render;
    first_set.materials[static_cast<size_t>(first_set.mesh_material_index[0])].occlusion_uv_set = 0;
    float first_middle = 0.0f;
    float first_rim = 0.0f;
    middle_and_rim(first_set, first_middle, first_rim);
    std::printf("  first set: middle %.3f, rim %.3f\n", first_middle, first_rim);
    Expect(first_middle / first_rim > 0.9f, "read with the first set (a white corner of the map), the middle stays bright");

    // --- Impostor baking: the square lying flat, seen from straight above in the middle frame ---
    poligon::ImpostorPart part;
    part.mesh = square->render.meshes[0];
    part.material = square->render.materials[static_cast<size_t>(square->render.mesh_material_index[0])];
    part.transform = glm::rotate(glm::mat4(1.0f), glm::radians(-90.0f), glm::vec3(1.0f, 0.0f, 0.0f));
    poligon::Impostor impostor;
    renderer.BakeImpostor(&part, 1, 3, 32, impostor);
    // Frame (1, 1) spans pixels 32..63; the square fills about 11 pixels around its middle (48).
    const std::uint8_t* baked_middle = PixelAt(impostor.normal, 48, 48);
    const std::uint8_t* baked_rim = PixelAt(impostor.normal, 40, 40);
    const std::uint8_t* beyond = PixelAt(impostor.normal, 35, 48);
    std::printf("  baked occlusion: middle %d, rim %d, beyond the outline %d (coverage %d)\n", baked_middle[3], baked_rim[3],
                beyond[3], PixelAt(impostor.color, 35, 48)[3]);
    Expect(std::abs(baked_middle[3] - 64) <= 16 && baked_rim[3] > 230, "the impostor's normal alpha holds the occlusion");
    Expect(PixelAt(impostor.color, 35, 48)[3] == 0 && beyond[3] > 230,
           "next to the outline the occlusion is spread from the neighbors, not left at 0");
    return test::ExitCode();
}
