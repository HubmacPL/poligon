// Checks loading models in the background (AssetLibrary::RequestModels): the same list loaded
// with one and with four loading threads gives the same renderer handles and the same data,
// from a cooked folder and from an archive alike; a missing model is reported by name and the
// others load; no UploadLoadedModels call sends more than its limit, unless it sends a single
// model larger than the limit; LoadModel on a requested model loads it once.
// Usage: model_loading_test d3d12|vulkan OUTPUT_DIRECTORY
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

std::uint64_t HashBytes(std::uint64_t hash, const void* data, size_t size) {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    for (size_t i = 0; i < size; ++i) {
        hash = (hash ^ bytes[i]) * 1099511628211ull;
    }
    return hash;
}

// Every renderer handle of a loaded model and a hash of its data, as text to compare.
std::string Describe(const poligon::LoadedModel& model) {
    std::string text;
    for (const poligon::MeshHandle mesh : model.render.meshes) {
        text += " m" + std::to_string(mesh.id);
    }
    for (const poligon::Material& material : model.render.materials) {
        text += " t" + std::to_string(material.texture.id) + "," + std::to_string(material.normal_texture.id) + "," +
                std::to_string(material.orm_texture.id) + "," + std::to_string(material.emissive_texture.id) + "," +
                std::to_string(material.occlusion_texture.id);
    }
    for (const std::vector<poligon::MeshHandle>& level : model.lod_meshes) {
        for (const poligon::MeshHandle mesh : level) {
            text += " l" + std::to_string(mesh.id);
        }
    }
    text += " i" + std::to_string(model.impostor.id);
    std::uint64_t hash = 14695981039346656037ull;
    for (const poligon::ModelMesh& mesh : model.model.meshes) {
        hash = HashBytes(hash, mesh.vertices.data(), mesh.vertices.size() * sizeof(poligon::MeshVertex));
        hash = HashBytes(hash, mesh.indices.data(), mesh.indices.size() * sizeof(std::uint32_t));
    }
    return text + " h" + std::to_string(hash) + "\n";
}

struct Run {
    std::string description;  // every model's handles and data, in list order
    bool limit_kept = true;
    std::vector<std::string> errors;
};

// Loads `names` from `place` into a new renderer with `threads` loading threads, uploading
// at most `limit` bytes a call (0: FinishLoading at once).
Run Load(const poligon::RendererConfig& config, const fs::path& place, const std::vector<std::string>& names, int threads,
         std::uint64_t limit) {
    Run run;
    poligon::Renderer renderer(config);
    poligon::AssetLibrary library;
    std::string error;
    test::Expect(library.Open(place.string().c_str(), error), "the cooked assets open");
    library.SetLoadingThreadCount(threads);
    library.RequestModels(names);
    if (limit == 0) {
        library.FinishLoading(renderer);
    } else {
        while (!library.GetLoadProgress().IsDone()) {
            const poligon::ModelLoadProgress before = library.GetLoadProgress();
            const std::uint64_t sent = library.UploadLoadedModels(renderer, limit);
            const poligon::ModelLoadProgress after = library.GetLoadProgress();
            const int uploaded = (after.models_done - after.failed_count) - (before.models_done - before.failed_count);
            if (sent > limit && uploaded != 1) {
                std::printf("  %llu bytes in one call, %d models\n", static_cast<unsigned long long>(sent), uploaded);
                run.limit_kept = false;
            }
        }
    }
    run.errors = library.GetLoadErrors();
    for (const std::string& name : names) {
        const poligon::LoadedModel* model = library.FindModel(name);
        run.description += name + (model != nullptr ? Describe(*model) : " none\n");
    }
    return run;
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
        std::printf("usage: model_loading_test d3d12|vulkan OUTPUT_DIRECTORY\n");
        return 2;
    }
    const fs::path root = fs::path(argv[2]) / (std::string("model_loading_test_") + argv[1]);
    std::error_code ec;
    fs::remove_all(root, ec);
    const fs::path source = root / "source";
    const fs::path cooked = root / "cooked";
    fs::create_directories(source, ec);
    std::string error;

    // Eight boxes with pictures of 32 to 256 pixels, one cooked model each.
    std::string list_text = "poligon-assets 1\n";
    std::vector<std::string> names;
    for (int i = 0; i < 8; ++i) {
        const std::string id = "box" + std::to_string(i);
        const std::uint8_t light[4] = {static_cast<std::uint8_t>(100 + i * 15), 180, 120, 255};
        const std::uint8_t dark[4] = {30, static_cast<std::uint8_t>(40 + i * 20), 60, 255};
        const int size = 32 << (i % 4);
        poligon::SaveImageToPng((source / (id + ".png")).string().c_str(), poligon::MakeCheckerImage(size, size, 4, light, dark));
        std::ofstream(source / (id + ".mtl")) << "newmtl paint\nKd 1 1 1\nmap_Kd " << id << ".png\n";
        // Each box a little larger than the one before, so that their vertices differ.
        const float s = 1.0f + static_cast<float>(i) * 0.25f;
        std::ofstream obj(source / (id + ".obj"));
        obj << "mtllib " << id << ".mtl\n";
        for (int corner = 0; corner < 8; ++corner) {
            obj << "v " << ((corner & 1) != 0 ? s : -s) << " " << ((corner & 4) != 0 ? s : 0.0f) << " " << ((corner & 2) != 0 ? s : -s) << "\n";
        }
        obj << "vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\nusemtl paint\n"
               "f 5/1 7/4 8/3 6/2\nf 1/1 2/2 4/3 3/4\nf 1/1 5/4 6/3 2/2\nf 4/1 8/4 7/3 3/2\nf 2/1 6/4 8/3 4/2\nf 3/1 7/4 5/3 1/2\n";
        list_text += "\nmodel props/" + id + "\nsource " + id + ".obj\n";
        names.push_back("props/" + id);
    }
    const fs::path list_path = root / "assets.txt";
    std::ofstream(list_path) << list_text;
    poligon::AssetList list;
    Expect(poligon::LoadAssetList(list_path.string().c_str(), list, error), "the asset list loads");
    const poligon::CookReport report = poligon::CookAssets(list, list_path.string().c_str(), source.string().c_str(), cooked.string().c_str());
    Expect(report.cooked == 8 && report.errors.empty(), "the eight boxes are cooked");
    const fs::path archive = root / "assets.parchive";
    Expect(poligon::PackAssets(cooked.string().c_str(), archive.string().c_str(), error), "the cooked folder packs into an archive");
    // One name that is not there, among the others.
    names.insert(names.begin() + 3, "props/missing");

    poligon::RendererConfig config;
    config.width = 64;
    config.height = 64;
    config.headless = true;
    config.enable_validation = true;
    config.backend = backend;

    std::string first_description;
    for (const fs::path& place : {cooked, archive}) {
        const std::string where = place == cooked ? "folder" : "archive";
        const Run one_thread = Load(config, place, names, 1, 0);
        const Run four_threads = Load(config, place, names, 4, 4096);
        Expect(one_thread.description == four_threads.description,
               ("one and four loading threads give the same handles and data, from the " + where).c_str());
        if (one_thread.description != four_threads.description) {
            std::printf("one thread:\n%sfour threads:\n%s", one_thread.description.c_str(), four_threads.description.c_str());
        }
        Expect(one_thread.description.find("props/box7 m") != std::string::npos &&
                   one_thread.description.find("props/missing none") != std::string::npos,
               ("the boxes load and the missing model does not, from the " + where).c_str());
        Expect(one_thread.errors.size() == 1 && one_thread.errors[0].find("props/missing") != std::string::npos &&
                   four_threads.errors == one_thread.errors,
               ("the missing model's error names it, from the " + where).c_str());
        Expect(four_threads.limit_kept, ("no call uploads more than the limit, except a single larger model, from the " + where).c_str());
        if (first_description.empty()) {
            first_description = one_thread.description;
        } else {
            Expect(one_thread.description == first_description, "the folder and the archive give the same handles and data");
        }
    }

    // LoadModel on a model that is requested and not uploaded yet loads it once.
    {
        poligon::Renderer renderer(config);
        poligon::AssetLibrary library;
        Expect(library.Open(archive.string().c_str(), error), "the archive opens");
        library.SetLoadingThreadCount(2);
        library.RequestModels(names);
        const poligon::LoadedModel* direct = library.LoadModel(renderer, "props/box6", error);
        Expect(direct != nullptr, "LoadModel gives a requested model at once");
        library.RequestModels({"props/box6", "props/box2"});
        Expect(!library.FinishLoading(renderer), "FinishLoading reports that a model failed");
        const poligon::ModelLoadProgress progress = library.GetLoadProgress();
        Expect(library.FindModel("props/box6") == direct && library.LoadModel(renderer, "props/box6", error) == direct,
               "a model loaded by LoadModel and requested is the same object");
        Expect(progress.model_count == 9 && progress.models_done == 9 && progress.failed_count == 1 &&
                   progress.bytes_done == progress.byte_count && progress.byte_count > 0,
               "the progress counts each requested model once");
        Expect(library.LoadModel(renderer, "props/missing", error) == nullptr && error.find("props/missing") != std::string::npos,
               "LoadModel of the failed model gives its error");
    }
    return test::ExitCode();
}
