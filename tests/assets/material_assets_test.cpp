// Checks material shaders in the asset list (docs/en/shaders.md): a "shader" asset, a model's
// material block with a parameter and a texture made from the alpha of the material's normal
// map (channels a, BC4), the extra vertex stream kept from a glTF COLOR_0 for a shader that
// reads it, both cooked, loaded by name and drawn; and the list's mistakes reported with
// their line (an unknown parameter, a wrong number of values, an unknown texture, a shader
// that is not in the list).
// Usage: material_assets_test d3d12|vulkan OUTPUT_DIRECTORY TEST_MATERIAL.pshader TEST_EXTRA.pshader
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "poligon/assets/assets.h"
#include "poligon/assets/cooking.h"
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

// A 2 x 2 m square facing +z with one material `material_name`. With `normal_image` set, the
// material has a normal map; with `colored`, every vertex has COLOR_0 (0.5, 0, 0, 1).
void WriteSquare(const fs::path& path, const std::string& material_name, const std::string& normal_image, bool colored) {
    const float positions[12] = {-1, -1, 0, 1, -1, 0, 1, 1, 0, -1, 1, 0};
    const float normals[12] = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
    const float uv[8] = {0, 1, 1, 1, 1, 0, 0, 0};
    const float colors[16] = {0.5f, 0, 0, 1, 0.5f, 0, 0, 1, 0.5f, 0, 0, 1, 0.5f, 0, 0, 1};
    const unsigned short indices[6] = {0, 1, 2, 0, 2, 3};
    std::vector<unsigned char> buffer(204, 0);
    std::memcpy(buffer.data(), positions, 48);
    std::memcpy(buffer.data() + 48, normals, 48);
    std::memcpy(buffer.data() + 96, uv, 32);
    std::memcpy(buffer.data() + 128, colors, 64);
    std::memcpy(buffer.data() + 192, indices, 12);
    std::string attributes = "\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2";
    if (colored) {
        attributes += ",\"COLOR_0\":3";
    }
    std::string material = "{\"name\":\"" + material_name +
                           "\",\"pbrMetallicRoughness\":{\"baseColorFactor\":[1,1,1,1],\"metallicFactor\":0,\"roughnessFactor\":1}";
    std::string textures;
    if (!normal_image.empty()) {
        material += ",\"normalTexture\":{\"index\":0}";
        textures = ",\"textures\":[{\"source\":0}],\"images\":[{\"uri\":\"" + normal_image + "\"}]";
    }
    material += "}";
    WriteText(path, "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"name\":\"Square\",\"mesh\":0}],"
                    "\"meshes\":[{\"primitives\":[{\"attributes\":{" +
                        attributes + "},\"indices\":4,\"material\":0}]}],\"materials\":[" + material + "]" + textures +
                        ",\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\",\"min\":[-1,-1,0],"
                        "\"max\":[1,1,0]},{\"bufferView\":1,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\"},"
                        "{\"bufferView\":2,\"componentType\":5126,\"count\":4,\"type\":\"VEC2\"},"
                        "{\"bufferView\":3,\"componentType\":5126,\"count\":4,\"type\":\"VEC4\"},"
                        "{\"bufferView\":4,\"componentType\":5123,\"count\":6,\"type\":\"SCALAR\"}],"
                        "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":48},{\"buffer\":0,\"byteOffset\":48,\"byteLength\":48},"
                        "{\"buffer\":0,\"byteOffset\":96,\"byteLength\":32},{\"buffer\":0,\"byteOffset\":128,\"byteLength\":64},"
                        "{\"buffer\":0,\"byteOffset\":192,\"byteLength\":12}],"
                        "\"buffers\":[{\"byteLength\":204,\"uri\":\"data:application/octet-stream;base64," +
                        Base64(buffer) + "\"}]}");
}

std::string Joined(const std::vector<std::string>& lines) {
    std::string text;
    for (const std::string& line : lines) {
        text += line + "\n";
    }
    return text;
}

} // namespace

int main(int argc, char** argv) {
    using test::Expect;
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    poligon::GraphicsBackend backend = poligon::GraphicsBackend::Default;
    if (argc == 5 && std::strcmp(argv[1], "d3d12") == 0) {
        backend = poligon::GraphicsBackend::Direct3D12;
    } else if (argc == 5 && std::strcmp(argv[1], "vulkan") == 0) {
        backend = poligon::GraphicsBackend::Vulkan;
    } else {
        std::printf("usage: material_assets_test d3d12|vulkan OUTPUT_DIRECTORY TEST_MATERIAL.pshader TEST_EXTRA.pshader\n");
        return 2;
    }
    const fs::path root = fs::path(argv[2]) / (std::string("material_assets_test_") + argv[1]);
    const fs::path source = root / "source";
    const fs::path cooked = root / "cooked";
    std::error_code ignored;
    fs::remove_all(root, ignored);
    fs::create_directories(source);

    // A normal map whose alpha holds a leaf's thickness (128 of 255): what a game's leaf reads.
    poligon::Image normal_map = poligon::MakeSolidImage(16, 16, 128, 128, 255);
    for (size_t i = 0; i < normal_map.pixels.size(); i += 4) {
        normal_map.pixels[i + 3] = 128;
    }
    poligon::SaveImageToPng((source / "leaf_normal.png").string().c_str(), normal_map);
    WriteSquare(source / "leaf.gltf", "Leaf", "leaf_normal.png", false);
    WriteSquare(source / "colored.gltf", "Colored", "", true);

    const std::string shaders = "shader test_material\nsource " + fs::absolute(argv[3]).generic_string() + "\n" +
                                "shader test_extra\nsource " + fs::absolute(argv[4]).generic_string() + "\n";
    const std::string list_text = "poligon-assets 1\n" + shaders +
                                  "model test/leaf\n"
                                  "source leaf.gltf\n"
                                  "material Leaf\n"
                                  "material_shader test_material\n"
                                  "parameter tint 1 1 1\n"
                                  "material_texture pattern from normal channels a format bc4 color 0\n"
                                  "model test/colored\n"
                                  "source colored.gltf\n"
                                  "material Colored\n"
                                  "material_shader test_extra\n";
    WriteText(root / "assets.txt", list_text);
    poligon::AssetList list;
    std::string error;
    Expect(poligon::LoadAssetList((root / "assets.txt").string().c_str(), list, error), "the list with shaders and material blocks reads");
    if (!error.empty()) {
        std::printf("  %s\n", error.c_str());
    }
    const poligon::CookReport report =
        poligon::CookAssets(list, (root / "assets.txt").string().c_str(), source.string().c_str(), cooked.string().c_str());
    std::printf("  cooked %d, errors: %s\n", report.cooked, Joined(report.errors).c_str());
    Expect(report.errors.empty() && report.cooked == 4, "two shaders and two models cook");
    Expect(fs::exists(cooked / "test_material.pshader"), "the shader is cooked into the folder");

    poligon::RendererConfig config;
    config.width = kSize;
    config.height = kSize;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;
    config.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    config.post.tone_mapping = poligon::ToneMapping::None;
    poligon::Renderer renderer(config);
    poligon::AssetLibrary library;
    Expect(library.Open(cooked.string().c_str(), error), "the cooked folder opens");
    const poligon::LoadedModel* leaf = library.LoadModel(renderer, "test/leaf", error);
    const poligon::LoadedModel* colored = library.LoadModel(renderer, "test/colored", error);
    Expect(leaf != nullptr && colored != nullptr, "both models load");
    if (leaf == nullptr || colored == nullptr) {
        std::printf("  %s\n", error.c_str());
        return test::ExitCode();
    }
    const poligon::Material& leaf_material = leaf->render.materials[0];
    Expect(leaf_material.shader.id != 0 && leaf_material.shader.package != nullptr &&
               leaf_material.shader.package->name == "test_material",
           "the leaf's material uses the shader");
    Expect(leaf_material.shader_values != nullptr && leaf_material.shader_values->textures[0].id != 0,
           "the shader's texture is set from the list");
    Expect(library.LoadMaterialShader(renderer, "test_material", error).id == leaf_material.shader.id,
           "the library makes each shader once");

    const auto draw = [&](const poligon::LoadedModel& model) {
        poligon::Camera camera;
        camera.position = {0.0, 0.0, 3.0};
        camera.target = {0.0, 0.0, 0.0};
        poligon::DirectionalLight light;
        light.color = {0.0f, 0.0f, 0.0f, 1.0f};
        light.ambient = {1.0f, 1.0f, 1.0f, 1.0f};
        poligon::Environment environment;
        environment.shadows = false;
        renderer.BeginFrame(camera, light, environment);
        poligon::DrawModel(renderer, model.render, poligon::Transform{});
        renderer.EndFrame();
        poligon::Image frame;
        renderer.CaptureFrame(frame);
        const std::uint8_t* pixel = &frame.pixels[static_cast<size_t>((kSize / 2) * kSize + kSize / 2) * 4];
        return glm::ivec3(pixel[0], pixel[1], pixel[2]);
    };
    // The thickness (alpha 128 = 0.502) is the texture's red: 188, green and blue 0.
    const glm::ivec3 leaf_pixel = draw(*leaf);
    std::printf("  leaf: %d %d %d (expected 188 0 0)\n", leaf_pixel.x, leaf_pixel.y, leaf_pixel.z);
    Expect(std::abs(leaf_pixel.x - 188) <= 2 && leaf_pixel.y <= 2 && leaf_pixel.z <= 2,
           "the normal map's alpha reaches the shader as a texture of its own");
    // The vertices' color (0.5, 0, 0) from COLOR_0 through the extra stream: 188.
    const glm::ivec3 colored_pixel = draw(*colored);
    std::printf("  colored: %d %d %d (expected 188 0 0)\n", colored_pixel.x, colored_pixel.y, colored_pixel.z);
    Expect(std::abs(colored_pixel.x - 188) <= 2 && colored_pixel.y <= 2, "glTF COLOR_0 reaches the shader through the extra stream");

    // --- Mistakes of the list, each named with its line ---
    struct Mistake {
        const char* lines;   // the model's material block
        const char* expect;  // in the error
    };
    const Mistake mistakes[] = {
        {"material Leaf\nmaterial_shader test_material\nparameter no_such 1\n", "has no parameter"},
        {"material Leaf\nmaterial_shader test_material\nparameter tint 1 1\n", "takes 3 values, given 2"},
        {"material Leaf\nmaterial_shader test_material\nparameter tint 1 x 1\n", "not a number"},
        {"material Leaf\nmaterial_shader test_material\nmaterial_texture nope from normal\n", "has no texture"},
        {"material Nothing\nmaterial_shader test_material\n", "has no material"},
    };
    for (const Mistake& mistake : mistakes) {
        const std::string text = "poligon-assets 1\n" + shaders + "model test/wrong\nsource leaf.gltf\n" + mistake.lines;
        poligon::AssetList wrong;
        std::string parse_error;
        Expect(poligon::ParseAssetList(text, wrong, parse_error), "the list reads; the mistake shows when cooking");
        const poligon::CookReport wrong_report =
            poligon::CookAssets(wrong, nullptr, source.string().c_str(), (root / "cooked_wrong").string().c_str());
        const std::string reported = Joined(wrong_report.errors);
        std::printf("  mistake: %s", reported.c_str());
        Expect(reported.find(mistake.expect) != std::string::npos && reported.find("line ") != std::string::npos,
               "the cooker names the mistake and its line");
    }
    {
        poligon::AssetList wrong;
        std::string parse_error;
        const bool parsed = poligon::ParseAssetList(
            "poligon-assets 1\nmodel test/wrong\nsource leaf.gltf\nmaterial Leaf\nmaterial_shader missing\n", wrong, parse_error);
        std::printf("  unknown shader: %s\n", parse_error.c_str());
        Expect(!parsed && parse_error.find("line 4") != std::string::npos, "a shader that is not in the list is refused with its line");
    }
    return test::ExitCode();
}
