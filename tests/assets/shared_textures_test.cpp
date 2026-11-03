// Checks that cooked models share their textures: an image cooked once whichever models use it,
// from one file, from a copy under another name or from inside a model file; the same image
// as a cut-out gets a texture of its own; model files hold no images; a changed image recooks
// only the models that use it and its old texture goes; a texture file that is missing makes
// its model cook again. Loaded, the models that share an image get one texture handle, and
// the graphics card holds each texture once (the renderer's own count agrees, a BC4 occlusion
// image included); the pictures
// are those of the images; unloading frees a texture only with its last model, and a model
// unloaded loads again. Loading threads give the same handles with one thread or four;
// LoadModel on a requested model shares too; two cooked folders, or a folder and an archive,
// opened as one library share their textures; a missing texture fails its model by name and
// the others load.
// Usage: shared_textures_test d3d12|vulkan OUTPUT_DIRECTORY
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "poligon/assets/assets.h"
#include "poligon/assets/cooking.h"
#include "poligon/assets/model.h"
#include "poligon/core/binary_io.h"
#include "poligon/render/renderer.h"
#include "test_support.h"

namespace {

namespace fs = std::filesystem;

constexpr int kSize = 64;

void WriteText(const fs::path& path, const std::string& text) {
    std::ofstream file(path, std::ios::binary);
    file << text;
}

std::string Base64(const std::vector<std::uint8_t>& bytes) {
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

// One 2 x 2 m square facing +z whose material has the base color texture `image_uri` (a file
// next to the model or a data: URI), cut out at 0.5 when `cutout`, and an occlusion image of
// its own when `occlusion_uri` is given (BC4).
void WriteSquare(const fs::path& path, const std::string& image_uri, bool cutout, const std::string& occlusion_uri = "") {
    const float positions[12] = {-1, -1, 0, 1, -1, 0, 1, 1, 0, -1, 1, 0};
    const float normals[12] = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
    const float uv[8] = {0, 1, 1, 1, 1, 0, 0, 0};
    const unsigned short indices[6] = {0, 1, 2, 0, 2, 3};
    std::vector<std::uint8_t> buffer(140, 0);
    std::memcpy(buffer.data(), positions, 48);
    std::memcpy(buffer.data() + 48, normals, 48);
    std::memcpy(buffer.data() + 96, uv, 32);
    std::memcpy(buffer.data() + 128, indices, 12);
    const std::string mode = cutout ? "\"alphaMode\":\"MASK\",\"alphaCutoff\":0.5," : "";
    const std::string occlusion = occlusion_uri.empty() ? "" : "\"occlusionTexture\":{\"index\":1},";
    const std::string textures = occlusion_uri.empty() ? "{\"source\":0}" : "{\"source\":0},{\"source\":1}";
    const std::string images = "{\"uri\":\"" + image_uri + "\"}" + (occlusion_uri.empty() ? "" : ",{\"uri\":\"" + occlusion_uri + "\"}");
    WriteText(path, "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"name\":\"Square\",\"mesh\":0}],"
                    "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2},\"indices\":3,\"material\":0}]}],"
                    "\"materials\":[{\"name\":\"Painted\"," + mode + occlusion +
                        "\"pbrMetallicRoughness\":{\"metallicFactor\":0,\"roughnessFactor\":1,\"baseColorTexture\":{\"index\":0}}}],"
                        "\"textures\":[" + textures + "],\"images\":[" + images + "],"
                        "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\",\"min\":[-1,-1,0],"
                        "\"max\":[1,1,0]},{\"bufferView\":1,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\"},"
                        "{\"bufferView\":2,\"componentType\":5126,\"count\":4,\"type\":\"VEC2\"},"
                        "{\"bufferView\":3,\"componentType\":5123,\"count\":6,\"type\":\"SCALAR\"}],"
                        "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":48},{\"buffer\":0,\"byteOffset\":48,\"byteLength\":48},"
                        "{\"buffer\":0,\"byteOffset\":96,\"byteLength\":32},{\"buffer\":0,\"byteOffset\":128,\"byteLength\":12}],"
                        "\"buffers\":[{\"byteLength\":140,\"uri\":\"data:application/octet-stream;base64," +
                        Base64(buffer) + "\"}]}");
}

// An image of two colors in stripes, so that its content matters.
poligon::Image MakeStripes(std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    poligon::Image image = poligon::MakeSolidImage(32, 32, r, g, b);
    for (int y = 0; y < 32; ++y) {
        for (int x = 16; x < 32; ++x) {
            std::uint8_t* pixel = &image.pixels[static_cast<size_t>(y * 32 + x) * 4];
            pixel[0] = static_cast<std::uint8_t>(pixel[0] / 2);
            pixel[1] = static_cast<std::uint8_t>(pixel[1] / 2);
            pixel[2] = static_cast<std::uint8_t>(pixel[2] / 2);
        }
    }
    return image;
}

poligon::CookReport Cook(const fs::path& list, const fs::path& source, const fs::path& cooked) {
    poligon::AssetList assets;
    std::string error;
    if (!poligon::LoadAssetList(list.string().c_str(), assets, error)) {
        std::printf("  %s\n", error.c_str());
    }
    return poligon::CookAssets(assets, list.string().c_str(), source.string().c_str(), cooked.string().c_str());
}

int CountSharedTextures(const fs::path& cooked) {
    int count = 0;
    std::error_code ec;
    for (fs::directory_iterator it(cooked / "shared_textures", ec), end; !ec && it != end; it.increment(ec)) {
        count += it->path().extension() == ".ptex" ? 1 : 0;
    }
    return count;
}

// Sets every file of a folder to `seconds` ago.
void AgeFiles(const fs::path& folder, int seconds) {
    std::error_code ec;
    const fs::file_time_type time = fs::file_time_type::clock::now() - std::chrono::seconds(seconds);
    for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file()) {
            fs::last_write_time(it->path(), time, ec);
        }
    }
}

poligon::TextureHandle ColorTexture(const poligon::LoadedModel* model) {
    return model != nullptr ? model->render.materials[0].texture : poligon::TextureHandle{};
}

poligon::RendererConfig MakeConfig(poligon::GraphicsBackend backend) {
    poligon::RendererConfig config;
    config.width = kSize;
    config.height = kSize;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;
    config.msaa_samples = 1;
    config.post.tone_mapping = poligon::ToneMapping::None;
    config.post.auto_exposure = false;
    return config;
}

// A picture of the model's square filling the view.
poligon::Image Picture(poligon::Renderer& renderer, const poligon::LoadedModel& model) {
    poligon::Camera camera;
    camera.position = {0.0, 0.0, 1.2};
    camera.target = {0.0, 0.0, 0.0};
    camera.up = {0.0f, 1.0f, 0.0f};
    poligon::DirectionalLight light;
    light.direction = {0.0f, 0.0f, -1.0f};
    poligon::Environment environment;
    renderer.BeginFrame(camera, light, environment);
    poligon::DrawModel(renderer, model.render, poligon::Transform{});
    renderer.EndFrame();
    poligon::Image picture;
    renderer.CaptureFrame(picture);
    return picture;
}

bool SamePicture(const poligon::Image& a, const poligon::Image& b) {
    return a.width == b.width && a.height == b.height && a.pixels == b.pixels;
}

// The left half of the picture brighter than the right one: the stripes of the image show.
bool ShowsStripes(const poligon::Image& picture) {
    const std::uint8_t* left = &picture.pixels[static_cast<size_t>((kSize / 2) * kSize + kSize / 4) * 4];
    const std::uint8_t* right = &picture.pixels[static_cast<size_t>((kSize / 2) * kSize + kSize * 3 / 4) * 4];
    return left[0] + left[1] + left[2] > right[0] + right[1] + right[2] + 60;
}

const std::vector<std::string> kModels = {"m/a", "m/b", "m/c", "m/d", "m/e", "m/f"};

// Every color texture handle of the list's models, as text to compare between runs.
std::string LoadAndDescribe(poligon::GraphicsBackend backend, const fs::path& cooked, int threads) {
    poligon::Renderer renderer(MakeConfig(backend));
    poligon::AssetLibrary library;
    std::string error;
    library.Open(cooked.string().c_str(), error);
    library.SetLoadingThreadCount(threads);
    library.RequestModels(kModels);
    library.FinishLoading(renderer);
    std::string text;
    for (const std::string& name : kModels) {
        const poligon::LoadedModel* model = library.FindModel(name);
        text += name + "=" + (model != nullptr ? std::to_string(ColorTexture(model).id) + "/" + std::to_string(model->render.meshes[0].id) : "-") + " ";
    }
    return text;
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
        std::printf("usage: shared_textures_test d3d12|vulkan OUTPUT_DIRECTORY\n");
        return 2;
    }
    const fs::path root = fs::path(argv[2]) / (std::string("shared_textures_test_") + argv[1]);
    const fs::path source = root / "source";
    const fs::path cooked = root / "cooked";
    std::error_code ignored;
    fs::remove_all(root, ignored);
    fs::create_directories(source / "copies");
    std::string error;

    // --- Cooking ---
    // a, b: the same file; c: a copy of it under another name; d: the same file as a cut-out;
    // e: the same pixels inside the model file; f: another image, with an occlusion image.
    const poligon::Image wood = MakeStripes(200, 120, 60);
    poligon::SaveImageToPng((source / "wood.png").string().c_str(), wood);
    poligon::SaveImageToPng((source / "copies" / "wood_copy.png").string().c_str(), wood);
    poligon::SaveImageToPng((source / "other.png").string().c_str(), MakeStripes(60, 120, 200));
    poligon::SaveImageToPng((source / "ao.png").string().c_str(), poligon::MakeSolidImage(32, 32, 255, 255, 255));
    std::vector<std::uint8_t> png;
    Expect(poligon::ReadFileBytes(source / "wood.png", png), "the image file reads back");
    WriteSquare(source / "a.gltf", "wood.png", false);
    WriteSquare(source / "b.gltf", "wood.png", false);
    WriteSquare(source / "c.gltf", "copies/wood_copy.png", false);
    WriteSquare(source / "d.gltf", "wood.png", true);
    WriteSquare(source / "e.gltf", "data:image/png;base64," + Base64(png), false);
    WriteSquare(source / "f.gltf", "other.png", false, "ao.png");
    std::string list_text = "poligon-assets 1\n";
    for (const char letter : std::string("abcdef")) {
        list_text += std::string("\nmodel m/") + letter + "\nsource " + letter + ".gltf\n";
    }
    WriteText(root / "assets.txt", list_text);

    poligon::CookReport report = Cook(root / "assets.txt", source, cooked);
    for (const std::string& failure : report.errors) {
        std::printf("  %s\n", failure.c_str());
    }
    std::printf("  first cook: %d models, textures %d cooked, %d already cooked; %d used, %llu bytes (%llu as copies)\n", report.cooked,
                report.textures_cooked, report.textures_reused, report.shared_texture_count,
                static_cast<unsigned long long>(report.shared_texture_bytes), static_cast<unsigned long long>(report.texture_bytes_as_copies));
    Expect(report.cooked == 6 && report.errors.empty(), "the six models cook");
    Expect(report.textures_cooked == 4 && report.textures_reused == 3, "four textures are cooked, three uses find theirs cooked");
    Expect(report.shared_texture_count == 4 && CountSharedTextures(cooked) == 4,
           "four texture files: the image, its cut-out, the other image, the occlusion image");
    Expect(report.texture_bytes_as_copies > report.shared_texture_bytes * 3 / 2, "the report gives what copies would take");
    Expect(fs::file_size(cooked / "m" / "a.pmodel") < 2048, "a model file holds no image");

    report = Cook(root / "assets.txt", source, cooked);
    Expect(report.cooked == 0 && report.up_to_date == 6 && report.textures_cooked == 0 && report.textures_removed == 0,
           "cooked again, nothing changes");

    // Everything made a while ago, the cooked files after the sources; then one image changes now.
    AgeFiles(root, 20);
    AgeFiles(cooked, 10);
    poligon::SaveImageToPng((source / "other.png").string().c_str(), MakeStripes(60, 200, 120));
    report = Cook(root / "assets.txt", source, cooked);
    std::printf("  after other.png changed: %d models cooked, %d textures cooked, %d removed\n", report.cooked, report.textures_cooked,
                report.textures_removed);
    Expect(report.cooked == 1 && report.textures_cooked == 1 && report.textures_removed == 1,
           "a changed image recooks the one model that uses it, and its old texture goes");
    Expect(CountSharedTextures(cooked) == 4, "still four texture files");

    // A cooked texture lost: its models cook again.
    for (fs::directory_iterator it(cooked / "shared_textures"); it != fs::directory_iterator(); ++it) {
        poligon::CompressedImage image;
        if (poligon::LoadCompressedImage(it->path().string().c_str(), image, error) && image.format == poligon::TextureFormat::Bc3) {
            fs::remove(it->path());
            break;
        }
    }
    report = Cook(root / "assets.txt", source, cooked);
    std::printf("  after a texture file was lost: %d models cooked, %d textures cooked, %d files\n", report.cooked, report.textures_cooked,
                CountSharedTextures(cooked));
    Expect(report.cooked == 1 && report.textures_cooked == 1 && CountSharedTextures(cooked) == 4,
           "a missing texture file cooks its model again");

    WriteText(root / "bad.txt", "poligon-assets 1\n\nmodel shared_textures/x\nsource a.gltf\n");
    poligon::AssetList bad;
    Expect(!poligon::LoadAssetList((root / "bad.txt").string().c_str(), bad, error) && error.find("shared_textures/") != std::string::npos,
           "an asset name inside shared_textures/ is refused");

    // --- Loading and freeing ---
    {
        poligon::Renderer renderer(MakeConfig(backend));
        poligon::AssetLibrary library;
        Expect(library.Open(cooked.string().c_str(), error), "the cooked folder opens");
        // A first frame, for the renderer's own textures.
        renderer.BeginFrame(poligon::Camera{}, poligon::DirectionalLight{}, poligon::Environment{});
        renderer.EndFrame();
        const std::uint64_t bytes_before = renderer.GetFrameStats().texture_bytes;
        library.RequestModels(kModels);
        const poligon::ModelLoadProgress requested = library.GetLoadProgress();
        Expect(library.FinishLoading(renderer), "the models load");
        const poligon::ModelLoadProgress loaded = library.GetLoadProgress();
        std::uint64_t files = 0;
        for (const std::string& name : kModels) {
            files += fs::file_size(cooked / (name + ".pmodel"));
        }
        for (fs::directory_iterator it(cooked / "shared_textures"); it != fs::directory_iterator(); ++it) {
            files += it->path().extension() == ".ptex" ? fs::file_size(it->path()) : 0;
        }
        Expect(requested.byte_count == files && loaded.bytes_done == files, "the progress counts each texture file once");

        const poligon::LoadedModel* a = library.FindModel("m/a");
        const poligon::LoadedModel* b = library.FindModel("m/b");
        const poligon::LoadedModel* c = library.FindModel("m/c");
        const poligon::LoadedModel* d = library.FindModel("m/d");
        const poligon::LoadedModel* e = library.FindModel("m/e");
        const poligon::LoadedModel* f = library.FindModel("m/f");
        const std::uint32_t wood_id = ColorTexture(a).id;
        Expect(wood_id != 0 && ColorTexture(b).id == wood_id && ColorTexture(c).id == wood_id && ColorTexture(e).id == wood_id,
               "the models with the same image share one texture: same file, a copy, inside the model file");
        Expect(ColorTexture(d).id != 0 && ColorTexture(d).id != wood_id && ColorTexture(f).id != 0 && ColorTexture(f).id != wood_id &&
                   ColorTexture(d).id != ColorTexture(f).id,
               "the cut-out and the other image have textures of their own");
        poligon::ModelTextureStats stats = library.GetModelTextureStats();
        const std::uint64_t on_card = renderer.GetFrameStats().texture_bytes - bytes_before;
        std::printf("  loaded: %d textures, %d uses, %llu bytes (%llu as copies); the renderer counts %llu\n", stats.texture_count,
                    stats.uses, static_cast<unsigned long long>(stats.bytes), static_cast<unsigned long long>(stats.bytes_as_copies),
                    static_cast<unsigned long long>(on_card));
        Expect(stats.texture_count == 4 && stats.uses == 7, "four textures on the card for six models");
        Expect(on_card == stats.bytes, "the graphics card holds each texture once (BC4 counted as such)");

        const poligon::Image picture_a = Picture(renderer, *a);
        Expect(ShowsStripes(picture_a), "the shared texture draws its image");
        Expect(SamePicture(Picture(renderer, *c), picture_a) && SamePicture(Picture(renderer, *e), picture_a),
               "models sharing the texture draw the same picture");
        Expect(!SamePicture(Picture(renderer, *f), picture_a) && ShowsStripes(Picture(renderer, *f)), "the other image draws itself");

        const std::uint64_t all_bytes = stats.bytes;
        Expect(library.UnloadModel(renderer, "m/a"), "a loaded model unloads");
        stats = library.GetModelTextureStats();
        Expect(stats.texture_count == 4 && stats.uses == 6 && renderer.GetFrameStats().texture_bytes - bytes_before == all_bytes,
               "a texture other models use stays");
        Expect(library.FindModel("m/a") == nullptr && !library.UnloadModel(renderer, "m/a"), "an unloaded model is gone");
        Expect(SamePicture(Picture(renderer, *b), picture_a), "the model that shares it still draws");
        library.UnloadModel(renderer, "m/b");
        library.UnloadModel(renderer, "m/c");
        library.UnloadModel(renderer, "m/e");
        stats = library.GetModelTextureStats();
        Expect(stats.texture_count == 3 && stats.uses == 3 && renderer.GetFrameStats().texture_bytes - bytes_before == stats.bytes &&
                   stats.bytes < all_bytes,
               "the texture goes with its last model");
        library.RequestModels({"m/a"});
        Expect(library.FinishLoading(renderer), "an unloaded model can be requested again");
        a = library.FindModel("m/a");
        Expect(a != nullptr && SamePicture(Picture(renderer, *a), picture_a) && library.GetModelTextureStats().texture_count == 4,
               "loaded again, it draws as before");
        for (const std::string& name : {"m/a", "m/d", "m/f"}) {
            library.UnloadModel(renderer, name);
        }
        Expect(renderer.GetFrameStats().texture_bytes == bytes_before && library.GetModelTextureStats().texture_count == 0,
               "with every model unloaded no texture is left");
    }

    // --- Order and the ways of loading ---
    const std::string one_thread = LoadAndDescribe(backend, cooked, 1);
    const std::string four_threads = LoadAndDescribe(backend, cooked, 4);
    std::printf("  handles: %s\n", one_thread.c_str());
    Expect(one_thread == four_threads, "one loading thread and four give the same handles");
    {
        poligon::Renderer renderer(MakeConfig(backend));
        poligon::AssetLibrary library;
        library.Open(cooked.string().c_str(), error);
        library.RequestModels({"m/a", "m/b"});
        const poligon::LoadedModel* b = library.LoadModel(renderer, "m/b", error);  // ahead of a
        Expect(library.FinishLoading(renderer), "the rest of the requests load");
        Expect(b != nullptr && ColorTexture(b).id == ColorTexture(library.FindModel("m/a")).id,
               "a model loaded ahead of its request shares with the requested ones");
        const poligon::LoadedModel* c = library.LoadModel(renderer, "m/c", error);  // never requested
        Expect(c != nullptr && ColorTexture(c).id == ColorTexture(b).id, "LoadModel of a model not requested shares too");
    }

    // --- Several sources as one library ---
    const fs::path second_cooked = root / "second_cooked";
    WriteText(root / "second.txt", "poligon-assets 1\n\nmodel n/g\nsource c.gltf\n");
    report = Cook(root / "second.txt", source, second_cooked);
    Expect(report.cooked == 1 && report.textures_cooked == 1, "a second list cooks into its own folder");
    Expect(poligon::PackAssets(second_cooked.string().c_str(), (root / "second.pak").string().c_str(), error), "it packs into an archive");
    for (const fs::path& second : {second_cooked, root / "second.pak"}) {
        poligon::Renderer renderer(MakeConfig(backend));
        poligon::AssetLibrary library;
        Expect(library.Open({cooked.string(), second.string()}, error), "two sources open as one library");
        const poligon::LoadedModel* a = library.LoadModel(renderer, "m/a", error);
        const poligon::LoadedModel* g = library.LoadModel(renderer, "n/g", error);
        Expect(a != nullptr && g != nullptr && ColorTexture(a).id == ColorTexture(g).id && library.GetModelTextureStats().texture_count == 1,
               "models of two sources share the texture of the same image");
    }

    // --- A folder without its index of models' textures (made by hand, or by an older cooker) ---
    const fs::path no_index = root / "no_index_cooked";
    fs::copy(cooked, no_index, fs::copy_options::recursive);
    Expect(fs::remove(no_index / "shared_textures" / "models.txt"), "the cooked folder has an index of the models' textures");
    {
        poligon::Renderer renderer(MakeConfig(backend));
        poligon::AssetLibrary library;
        library.Open(no_index.string().c_str(), error);
        library.RequestModels(kModels);
        const std::uint64_t requested_bytes = library.GetLoadProgress().byte_count;
        Expect(library.FinishLoading(renderer), "without the index the models load");
        const poligon::ModelLoadProgress loaded = library.GetLoadProgress();
        std::uint64_t files = 0;
        for (const std::string& name : kModels) {
            files += fs::file_size(no_index / (name + ".pmodel"));
        }
        for (fs::directory_iterator it(no_index / "shared_textures"); it != fs::directory_iterator(); ++it) {
            files += it->path().extension() == ".ptex" ? fs::file_size(it->path()) : 0;
        }
        std::printf("  without the index: %llu bytes counted when requested, %llu when loaded, %llu in the files\n",
                    static_cast<unsigned long long>(requested_bytes), static_cast<unsigned long long>(loaded.byte_count),
                    static_cast<unsigned long long>(files));
        Expect(loaded.byte_count == files && loaded.bytes_done == files, "the textures are counted once they are found");
        Expect(ColorTexture(library.FindModel("m/a")).id == ColorTexture(library.FindModel("m/e")).id &&
                   library.GetModelTextureStats().texture_count == 4,
               "without the index the models still share");
    }

    // --- A missing texture ---
    const fs::path broken = root / "broken_cooked";
    fs::copy(cooked, broken, fs::copy_options::recursive);
    std::string lost_name;
    {
        std::vector<std::uint8_t> bytes;
        poligon::ReadFileBytes(broken / "m" / "f.pmodel", bytes);
        // The head names its one texture right after the header and the count.
        const std::string text(bytes.begin(), bytes.end());
        const size_t at = text.find("shared_textures/");
        lost_name = text.substr(at, 16 + 32);
    }
    fs::remove(broken / (lost_name + ".ptex"));
    {
        poligon::Renderer renderer(MakeConfig(backend));
        poligon::AssetLibrary library;
        library.Open(broken.string().c_str(), error);
        Expect(library.LoadModel(renderer, "m/f", error) == nullptr && error.find("m/f") != std::string::npos &&
                   error.find(lost_name) != std::string::npos,
               "LoadModel names the model and its missing texture");
        library.RequestModels({"m/a", "m/f", "m/b"});
        library.FinishLoading(renderer);
        const std::vector<std::string>& errors = library.GetLoadErrors();
        Expect(errors.size() == 1 && errors[0].find("m/f") != std::string::npos, "a requested model without its texture fails by name");
        Expect(library.FindModel("m/a") != nullptr && library.FindModel("m/b") != nullptr && library.FindModel("m/f") == nullptr,
               "the others load");
    }
    return test::ExitCode();
}
