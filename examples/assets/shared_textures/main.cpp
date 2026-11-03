// Example: models that share textures. Three boxes are cooked: two point at the same image
// file and the third at a copy of it under another name, so the cooker writes one texture
// for all three (shared_textures/ in the cooked folder) and the library sends it to the
// graphics card once. Unloading frees it only with the last box that uses it.
// Usage: example_shared_textures OUTPUT_FOLDER
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "poligon/assets/assets.h"
#include "poligon/assets/cooking.h"
#include "poligon/render/renderer.h"

namespace {

namespace fs = std::filesystem;

void WriteBox(const fs::path& folder, const std::string& id, const std::string& image) {
    std::ofstream(folder / (id + ".mtl")) << "newmtl bark\nKd 1 1 1\nmap_Kd " << image << "\n";
    std::ofstream(folder / (id + ".obj")) << "mtllib " << id << ".mtl\n"
                                          << "v -1 0 -1\nv 1 0 -1\nv 1 0 1\nv -1 0 1\nv -1 1 -1\nv 1 1 -1\nv 1 1 1\nv -1 1 1\n"
                                             "vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\nusemtl bark\n"
                                             "f 5/1 8/4 7/3 6/2\nf 1/1 2/2 3/3 4/4\nf 1/1 5/4 6/3 2/2\nf 3/1 7/4 8/3 4/2\n"
                                             "f 2/1 6/4 7/3 3/2\nf 4/1 8/4 5/3 1/2\n";
}

void PrintStats(const char* when, const poligon::AssetLibrary& library) {
    const poligon::ModelTextureStats stats = library.GetModelTextureStats();
    std::printf("%s: %d textures on the card, %.1f KB, used %d times (%.1f KB as copies)\n", when, stats.texture_count,
                static_cast<double>(stats.bytes) / 1024.0, stats.uses, static_cast<double>(stats.bytes_as_copies) / 1024.0);
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: example_shared_textures OUTPUT_FOLDER\n");
        return 2;
    }
    const fs::path folder = argv[1];
    const fs::path source = folder / "source";
    const fs::path cooked = folder / "cooked";
    std::error_code ignored;
    fs::remove_all(folder, ignored);
    fs::create_directories(source);

    const std::uint8_t light[4] = {150, 110, 70, 255};
    const std::uint8_t dark[4] = {80, 55, 30, 255};
    const poligon::Image bark = poligon::MakeCheckerImage(256, 256, 16, light, dark);
    poligon::SaveImageToPng((source / "bark.png").string().c_str(), bark);
    poligon::SaveImageToPng((source / "bark_copy.png").string().c_str(), bark);
    WriteBox(source, "crate", "bark.png");
    WriteBox(source, "shed", "bark.png");
    WriteBox(source, "fence", "bark_copy.png");
    const fs::path list_path = folder / "assets.txt";
    std::ofstream(list_path) << "poligon-assets 1\n\nmodel props/crate\nsource crate.obj\n\nmodel props/shed\nsource shed.obj\n\n"
                                "model props/fence\nsource fence.obj\n";

    poligon::AssetList list;
    std::string error;
    if (!poligon::LoadAssetList(list_path.string().c_str(), list, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    const poligon::CookReport report = poligon::CookAssets(list, list_path.string().c_str(), source.string().c_str(), cooked.string().c_str());
    std::printf("cooked %d models; their textures: %d cooked, %d found cooked already; %d in all, %.1f KB (%.1f KB as copies)\n",
                report.cooked, report.textures_cooked, report.textures_reused, report.shared_texture_count,
                static_cast<double>(report.shared_texture_bytes) / 1024.0, static_cast<double>(report.texture_bytes_as_copies) / 1024.0);

    poligon::RendererConfig config;
    config.width = 320;
    config.height = 180;
    config.headless = true;
    poligon::Renderer renderer(config);
    poligon::AssetLibrary library;
    if (!library.Open(cooked.string().c_str(), error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    const std::vector<std::string> names = {"props/crate", "props/shed", "props/fence"};
    library.RequestModels(names);
    if (!library.FinishLoading(renderer)) {
        std::fprintf(stderr, "example_shared_textures: %s\n", library.GetLoadErrors()[0].c_str());
        return 1;
    }
    PrintStats("all three loaded", library);
    const std::uint32_t crate_texture = library.FindModel("props/crate")->render.materials[0].texture.id;
    const bool shared = library.FindModel("props/fence")->render.materials[0].texture.id == crate_texture &&
                        library.GetModelTextureStats().texture_count == 1;

    library.UnloadModel(renderer, "props/crate");
    PrintStats("crate unloaded", library);
    library.UnloadModel(renderer, "props/shed");
    library.UnloadModel(renderer, "props/fence");
    PrintStats("all unloaded", library);
    if (!shared || library.GetModelTextureStats().texture_count != 0) {
        std::fprintf(stderr, "example_shared_textures: the boxes should share one texture, freed with the last of them\n");
        return 1;
    }
    return 0;
}
