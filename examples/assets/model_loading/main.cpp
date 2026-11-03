// Example: loading many models in the background with a loading bar. The library reads and
// unpacks the requested models on loading threads; the main loop sends a few of them to the
// graphics card each frame (at most a set number of bytes) and prints the progress.
// Here the example writes and cooks its own small models first, one of them asked for under
// a name that does not exist, to show how a failed model is reported.
// Usage: example_model_loading OUTPUT_FOLDER
//        example_model_loading OUTPUT_FOLDER --assets COOKED [--assets COOKED ...] [--threads N] [--limit MB] [--sequential]
//          loads every model of cooked folders (or of an archive made from one cooked folder,
//          given as --archive FILE), all of them as one library, and prints how long it took,
//          how much of it the main thread spent uploading and what the models' textures take
//          on the graphics card; --limit 0 uses FinishLoading (no frames), --sequential
//          LoadModel one model after another, for comparison.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "poligon/assets/assets.h"
#include "poligon/assets/cooking.h"
#include "poligon/render/renderer.h"

namespace {

namespace fs = std::filesystem;

// Cooks a few textured boxes of different sizes into `folder`/cooked; returns their names.
std::vector<std::string> CookExampleModels(const fs::path& folder) {
    const fs::path source = folder / "source";
    std::error_code ignored;
    fs::create_directories(source, ignored);
    std::string list = "poligon-assets 1\n";
    std::vector<std::string> names;
    for (int i = 0; i < 6; ++i) {
        const std::string id = "box" + std::to_string(i);
        const int size = 64 << (i % 4);  // pictures of 64 to 512 pixels
        const std::uint8_t light[4] = {static_cast<std::uint8_t>(120 + i * 20), 200, 150, 255};
        const std::uint8_t dark[4] = {60, 70, static_cast<std::uint8_t>(40 + i * 30), 255};
        poligon::SaveImageToPng((source / (id + ".png")).string().c_str(), poligon::MakeCheckerImage(size, size, 8, light, dark));
        std::ofstream(source / (id + ".mtl")) << "newmtl paint\nKd 1 1 1\nmap_Kd " << id << ".png\n";
        std::ofstream(source / (id + ".obj")) << "mtllib " << id << ".mtl\n"
                                              << "v -1 0 -1\nv 1 0 -1\nv 1 0 1\nv -1 0 1\nv -1 1 -1\nv 1 1 -1\nv 1 1 1\nv -1 1 1\n"
                                                 "vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\nusemtl paint\n"
                                                 "f 5/1 8/4 7/3 6/2\nf 1/1 2/2 3/3 4/4\nf 1/1 5/4 6/3 2/2\nf 3/1 7/4 8/3 4/2\n"
                                                 "f 2/1 6/4 7/3 3/2\nf 4/1 8/4 5/3 1/2\n";
        list += "\nmodel props/" + id + "\nsource " + id + ".obj\n";
        names.push_back("props/" + id);
    }
    const fs::path list_path = folder / "assets.txt";
    std::ofstream(list_path) << list;
    poligon::AssetList assets;
    std::string error;
    if (!poligon::LoadAssetList(list_path.string().c_str(), assets, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return {};
    }
    poligon::CookAssets(assets, list_path.string().c_str(), source.string().c_str(), (folder / "cooked").string().c_str());
    return names;
}

// Every model of a cooked folder, by name.
std::vector<std::string> ListModels(const fs::path& cooked) {
    std::vector<std::string> names;
    std::error_code ignored;
    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(cooked, ignored)) {
        if (entry.path().extension() == ".pmodel") {
            names.push_back(fs::relative(entry.path(), cooked).replace_extension().generic_string());
        }
    }
    std::sort(names.begin(), names.end());
    return names;
}

void PrintBar(const poligon::ModelLoadProgress& progress) {
    const double part = progress.byte_count > 0 ? static_cast<double>(progress.bytes_done) / static_cast<double>(progress.byte_count) : 1.0;
    const int filled = static_cast<int>(part * 30.0 + 0.5);
    std::printf("[%s%s] %3d%%  %d of %d models, %.1f of %.1f MB\n", std::string(static_cast<size_t>(filled), '#').c_str(),
                std::string(static_cast<size_t>(30 - filled), '.').c_str(), static_cast<int>(part * 100.0 + 0.5),
                progress.models_done, progress.model_count, static_cast<double>(progress.bytes_done) / 1048576.0,
                static_cast<double>(progress.byte_count) / 1048576.0);
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: example_model_loading OUTPUT_FOLDER [--assets COOKED ... [--archive FILE] [--threads N] [--limit MB] [--sequential]]\n");
        return 2;
    }
    std::vector<fs::path> assets;
    fs::path archive;
    int threads = 0;
    double limit_megabytes = -1.0;
    bool sequential = false;
    for (int i = 2; i < argc; ++i) {
        const bool has_value = i + 1 < argc;
        if (std::strcmp(argv[i], "--assets") == 0 && has_value) {
            assets.push_back(argv[++i]);
        } else if (std::strcmp(argv[i], "--archive") == 0 && has_value) {
            archive = argv[++i];
        } else if (std::strcmp(argv[i], "--threads") == 0 && has_value) {
            threads = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--limit") == 0 && has_value) {
            limit_megabytes = std::atof(argv[++i]);
        } else if (std::strcmp(argv[i], "--sequential") == 0) {
            sequential = true;
        } else {
            std::fprintf(stderr, "example_model_loading: unknown argument %s\n", argv[i]);
            return 2;
        }
    }

    std::vector<std::string> names;
    std::vector<std::string> opened;
    if (assets.empty()) {
        names = CookExampleModels(argv[1]);
        names.insert(names.begin() + 3, "props/missing");  // fails, and the others still load
        opened.push_back((fs::path(argv[1]) / "cooked").string());
    } else if (!archive.empty()) {
        names = ListModels(assets[0]);
        opened.push_back(archive.string());
    } else {
        for (const fs::path& folder : assets) {
            const std::vector<std::string> found = ListModels(folder);
            names.insert(names.end(), found.begin(), found.end());
            opened.push_back(folder.string());
        }
    }
    if (limit_megabytes < 0.0) {
        limit_megabytes = assets.empty() ? 0.0625 : 32.0;
    }
    poligon::RendererConfig config;
    config.width = 320;
    config.height = 180;
    config.headless = true;
    poligon::Renderer renderer(config);
    poligon::AssetLibrary library;
    std::string error;
    if (!library.Open(opened, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    if (threads > 0) {
        library.SetLoadingThreadCount(threads);
    }

    const auto started = std::chrono::steady_clock::now();
    int frames = 0;
    double upload_seconds = 0.0;
    double request_seconds = 0.0;
    if (sequential) {
        for (const std::string& name : names) {
            if (library.LoadModel(renderer, name, error) == nullptr) {
                std::printf("failed: %s\n", error.c_str());
            }
        }
    } else {
        // The loading screen: request everything, then each frame upload a little and draw the bar.
        const auto request_start = std::chrono::steady_clock::now();
        library.RequestModels(names);
        request_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - request_start).count();
        const std::uint64_t limit = static_cast<std::uint64_t>(limit_megabytes * 1048576.0);
        if (limit == 0) {
            library.FinishLoading(renderer);
        }
        while (!library.GetLoadProgress().IsDone()) {
            const auto upload_start = std::chrono::steady_clock::now();
            library.UploadLoadedModels(renderer, limit);
            upload_seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - upload_start).count();
            if (assets.empty()) {
                PrintBar(library.GetLoadProgress());
            }
            renderer.BeginFrame(poligon::Camera{}, poligon::DirectionalLight{}, poligon::Environment{});
            renderer.EndFrame();
            ++frames;
        }
        for (const std::string& failure : library.GetLoadErrors()) {
            std::printf("failed: %s\n", failure.c_str());
        }
    }
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    const poligon::ModelLoadProgress progress = library.GetLoadProgress();
    if (assets.empty()) {
        // The example's own check: every box is there, the missing one is not.
        for (const std::string& name : names) {
            if ((library.FindModel(name) != nullptr) != (name != "props/missing")) {
                std::fprintf(stderr, "example_model_loading: %s is not as expected\n", name.c_str());
                return 1;
            }
        }
        std::printf("loaded %d of %d models in %d frames\n", progress.models_done - progress.failed_count, progress.model_count, frames);
        return 0;
    }
    std::printf("%zu models, %.1f MB, from %s%s in %.3f s (%s, %d frames, %.3f s of them in RequestModels, %.3f s in "
                "UploadLoadedModels)\n",
                names.size(), static_cast<double>(progress.byte_count) / 1048576.0, opened[0].c_str(), opened.size() > 1 ? " and more" : "",
                seconds, sequential ? "LoadModel one after another" : (limit_megabytes == 0.0 ? "FinishLoading" : "UploadLoadedModels each frame"),
                frames, request_seconds, upload_seconds);
    const poligon::ModelTextureStats textures = library.GetModelTextureStats();
    const poligon::FrameStats stats = renderer.GetFrameStats();
    std::printf("shared textures: %d on the card, %.1f MB, used %d times (%.1f MB as copies); the renderer holds %.1f MB of textures, "
                "%.1f MB of buffers\n",
                textures.texture_count, static_cast<double>(textures.bytes) / 1048576.0, textures.uses,
                static_cast<double>(textures.bytes_as_copies) / 1048576.0, static_cast<double>(stats.texture_bytes) / 1048576.0,
                static_cast<double>(stats.buffer_bytes) / 1048576.0);
    return 0;
}
