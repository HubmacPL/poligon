// Loading cooked assets by name, from a cooked folder or an archive (AssetLibrary).
#include "poligon/assets/assets.h"

#include <atomic>
#include <chrono>
#include <deque>
#include <thread>

#include "poligon/core/worker.h"
#include "poligon/render/impostor.h"
#include "../asset_format.h"

namespace poligon {

using namespace asset_format;

namespace {

// A model read and unpacked, not yet on the graphics card. Made on any thread.
struct ParsedModel {
    std::unique_ptr<LoadedModel> loaded;
    int version = 0;
    size_t slots = 0;
    std::vector<CompressedImage> images;
    std::vector<bool> present;
    bool has_impostor = false;
    Impostor impostor_shape;
    CompressedImage impostor_color;
    CompressedImage impostor_normal;
    // What UploadParsedModel sends: image levels, vertices, indices, skin.
    std::uint64_t upload_bytes = 0;
};

std::uint64_t CountImageBytes(const CompressedImage& image) {
    std::uint64_t bytes = 0;
    for (const std::vector<std::uint8_t>& level : image.levels) {
        bytes += level.size();
    }
    return bytes;
}

std::uint64_t CountMeshBytes(const Model& model) {
    std::uint64_t bytes = 0;
    for (const ModelMesh& mesh : model.meshes) {
        bytes += mesh.vertices.size() * sizeof(MeshVertex) + mesh.indices.size() * sizeof(std::uint32_t) +
                 mesh.skin.size() * sizeof(SkinVertex);
    }
    return bytes;
}

// Unpacks one cooked model file's bytes; touches nothing shared, so it runs on loading threads.
bool ParseModel(const std::string& name, const std::vector<std::uint8_t>& bytes, ParsedModel& parsed, std::string& error) {
    // All headers have the same length.
    const std::string header = kModelFileHeader;
    const std::string header_version4 = kModelFileHeaderVersion4;
    const std::string header_version3 = kModelFileHeaderVersion3;
    const std::string header_version2 = kModelFileHeaderVersion2;
    int version = 0;
    if (bytes.size() >= header.size() && std::memcmp(bytes.data(), header.data(), header.size()) == 0) {
        version = 5;
    } else if (bytes.size() >= header_version4.size() &&
               std::memcmp(bytes.data(), header_version4.data(), header_version4.size()) == 0) {
        version = 4;
    } else if (bytes.size() >= header_version3.size() &&
               std::memcmp(bytes.data(), header_version3.data(), header_version3.size()) == 0) {
        version = 3;
    } else if (bytes.size() >= header_version2.size() &&
               std::memcmp(bytes.data(), header_version2.data(), header_version2.size()) == 0) {
        version = 2;
    } else {
        error = name + ": not a poligon model file";
        return false;
    }
    parsed.version = version;
    parsed.loaded = std::make_unique<LoadedModel>();
    LoadedModel& loaded = *parsed.loaded;
    Reader reader(bytes.data() + header.size(), bytes.size() - header.size());
    std::vector<std::uint8_t> animation_archive;
    if (!ReadModelData(reader, loaded.model, version) || !reader.Array(animation_archive)) {
        error = name + ": the model file is broken";
        return false;
    }
    if (!animation_archive.empty()) {
        std::string animation_error;
        loaded.animations = AnimationSet::LoadArchive(loaded.model.skeleton, animation_archive, animation_error);
        if (loaded.animations == nullptr) {
            error = name + ": " + animation_error;
            return false;
        }
    }
    parsed.slots = version >= 3 ? kModelImageSlots : 4;
    parsed.images.resize(loaded.model.materials.size() * parsed.slots);
    parsed.present.assign(parsed.images.size(), false);
    for (size_t i = 0; i < parsed.images.size(); ++i) {
        std::uint8_t has = 0;
        if (!reader.Raw(has) || (has != 0 && !ReadImage(reader, parsed.images[i]))) {
            error = name + ": the model file is broken";
            return false;
        }
        parsed.present[i] = has != 0;
    }
    std::uint32_t lod_count = 0;
    if (!reader.Raw(lod_count) || lod_count > 8) {
        error = name + ": the model file is broken";
        return false;
    }
    loaded.lod_models.resize(lod_count);
    for (Model& lod : loaded.lod_models) {
        if (!ReadModelData(reader, lod, version)) {
            error = name + ": the model file is broken";
            return false;
        }
    }
    std::uint8_t has_impostor = 0;
    if (!reader.Raw(has_impostor) ||
        (has_impostor != 0 &&
         (!reader.Raw(parsed.impostor_shape.frames_per_side) || !reader.Raw(parsed.impostor_shape.center) ||
          !reader.Raw(parsed.impostor_shape.radius) || !ReadImage(reader, parsed.impostor_color) ||
          !ReadImage(reader, parsed.impostor_normal)))) {
        error = name + ": the model file is broken";
        return false;
    }
    parsed.has_impostor = has_impostor != 0;
    for (Model& lod : loaded.lod_models) {
        // A skinned simpler level was exported with its own copy of the skeleton, whose joints
        // may be in another order: point its weights at the full model's joints by name, so
        // that every level is posed by the same joint matrices.
        std::vector<std::uint8_t> to_full(lod.skeleton.joints.size(), 0);
        for (size_t j = 0; j < lod.skeleton.joints.size(); ++j) {
            const int full = loaded.model.skeleton.FindJoint(lod.skeleton.joints[j].name.c_str());
            if (full < 0) {
                error = name + ": a simpler level has joint \"" + lod.skeleton.joints[j].name + "\", which the full model lacks";
                return false;
            }
            to_full[j] = static_cast<std::uint8_t>(full);
        }
        for (ModelMesh& mesh : lod.meshes) {
            for (SkinVertex& skin : mesh.skin) {
                for (std::uint8_t& joint : skin.joints) {
                    if (joint >= to_full.size()) {
                        error = name + ": the model file is broken";
                        return false;
                    }
                    joint = to_full[joint];
                }
            }
        }
    }

    parsed.upload_bytes = CountMeshBytes(loaded.model);
    for (const Model& lod : loaded.lod_models) {
        parsed.upload_bytes += CountMeshBytes(lod);
    }
    for (size_t i = 0; i < parsed.images.size(); ++i) {
        if (parsed.present[i]) {
            parsed.upload_bytes += CountImageBytes(parsed.images[i]);
        }
    }
    if (parsed.has_impostor) {
        parsed.upload_bytes += CountImageBytes(parsed.impostor_color) + CountImageBytes(parsed.impostor_normal);
    }
    return true;
}

// Sends a parsed model to the graphics card (main thread only): meshes and materials as
// UploadModel makes them, then the compressed textures, the simpler levels and the impostor.
std::unique_ptr<LoadedModel> UploadParsedModel(Renderer& renderer, ParsedModel& parsed) {
    std::unique_ptr<LoadedModel> loaded = std::move(parsed.loaded);
    loaded->render = UploadModel(renderer, loaded->model);
    const size_t slots = parsed.slots;
    const std::vector<CompressedImage>& images = parsed.images;
    const std::vector<bool>& present = parsed.present;
    for (size_t m = 0; m < loaded->render.materials.size(); ++m) {
        Material& material = loaded->render.materials[m];
        const size_t first = m * slots;
        if (present[first]) {
            material.texture = renderer.CreateTexture(images[first]);
        }
        if (present[first + 1]) {
            material.normal_texture = renderer.CreateTexture(images[first + 1]);
        }
        if (present[first + 2]) {
            material.orm_texture = renderer.CreateTexture(images[first + 2]);
        }
        if (present[first + 3]) {
            material.emissive_texture = renderer.CreateTexture(images[first + 3]);
        }
        if (slots > 4 && present[first + 4]) {
            material.occlusion_texture = renderer.CreateTexture(images[first + 4]);
        }
    }
    for (const Model& lod : loaded->lod_models) {
        std::vector<MeshHandle> meshes;
        for (const ModelMesh& mesh : lod.meshes) {
            const int vertex_count = static_cast<int>(mesh.vertices.size());
            const int index_count = static_cast<int>(mesh.indices.size());
            if (mesh.skin.empty()) {
                meshes.push_back(renderer.CreateMesh(mesh.vertices.data(), vertex_count, mesh.indices.data(), index_count));
            } else {
                meshes.push_back(renderer.CreateSkinnedMesh(mesh.vertices.data(), mesh.skin.data(), vertex_count,
                                                            mesh.indices.data(), index_count));
            }
        }
        loaded->lod_meshes.push_back(std::move(meshes));
    }
    if (parsed.has_impostor) {
        // Version 2 files hold impostors baked before occlusion went into the normal's alpha.
        loaded->impostor = renderer.CreateImpostor(parsed.impostor_color, parsed.impostor_normal,
                                                   parsed.impostor_shape.frames_per_side, parsed.impostor_shape.center,
                                                   parsed.impostor_shape.radius, parsed.version >= 3);
    }
    return loaded;
}

// Loading threads stop reading ahead while this much waits for the graphics card (except
// the model that is next in line), so that a long list does not sit in memory at once.
constexpr std::uint64_t kMaxParsedBytes = 512ull * 1024 * 1024;

} // namespace

struct AssetLibrary::Impl {
    enum class State { Waiting, Reading, Ready, Failed, Done };
    struct Request {
        std::string name;
        std::uint64_t file_bytes = 0;
        State state = State::Waiting;
        std::unique_ptr<ParsedModel> parsed;
        std::string error;
    };

    ~Impl() {
        // The loading threads read the requests: they stop before anything else goes.
        stopping = true;
        workers.clear();
    }

    // Safe from any thread: an archive is opened anew for every read.
    bool ReadFile(const std::string& file_name, std::vector<std::uint8_t>& bytes) const {
        if (is_archive) {
            const auto found = archive_table.find(HashName(file_name));
            if (found == archive_table.end()) {
                return false;
            }
            std::ifstream file(archive_path, std::ios::binary);
            bytes.resize(static_cast<size_t>(found->second.second));
            file.seekg(static_cast<std::streamoff>(found->second.first));
            return static_cast<bool>(file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())));
        }
        return !folder.empty() && ReadFileBytes(folder / file_name, bytes);
    }

    // Reads and unpacks a model on any thread.
    bool Parse(const std::string& name, ParsedModel& parsed, std::string& error) const {
        std::vector<std::uint8_t> bytes;
        if (!ReadFile(name + ".pmodel", bytes)) {
            error = "no cooked model \"" + name + "\"";
            return false;
        }
        return ParseModel(name, bytes, parsed, error);
    }

    std::uint64_t FileSize(const std::string& file_name) const {
        if (is_archive) {
            const auto found = archive_table.find(HashName(file_name));
            return found != archive_table.end() ? found->second.second : 0;
        }
        std::error_code ec;
        const std::uintmax_t size = fs::file_size(folder / file_name, ec);
        return ec ? 0 : static_cast<std::uint64_t>(size);
    }

    // What a loading thread does: reads and unpacks requested models, the earliest first,
    // until none is left.
    void ReadRequests() {
        while (!stopping) {
            size_t index = 0;
            std::string name;
            {
                MutexLock lock(requests_mutex);
                index = first_waiting;
                while (index < requests.size() && requests[index].state != State::Waiting) {
                    ++index;
                }
                first_waiting = index;
                if (index == requests.size()) {
                    return;
                }
                const bool may_read = parsed_bytes < kMaxParsedBytes || index == next_upload;
                if (may_read) {
                    requests[index].state = State::Reading;
                    name = requests[index].name;
                }
            }
            if (name.empty()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }
            Read(index, name);
        }
    }

    void Read(size_t index, const std::string& name) {
        auto parsed = std::make_unique<ParsedModel>();
        std::string error;
        const bool ok = Parse(name, *parsed, error);
        MutexLock lock(requests_mutex);
        Request& request = requests[index];
        if (ok) {
            parsed_bytes += parsed->upload_bytes;
            request.parsed = std::move(parsed);
            request.state = State::Ready;
        } else {
            request.error = error;
            request.state = State::Failed;
        }
    }

    // Main thread: a request that is ready or failed becomes a loaded model or an error.
    const LoadedModel* Finish(Renderer& renderer, Request& request, std::string& error) {
        std::unique_ptr<ParsedModel> parsed;
        {
            MutexLock lock(requests_mutex);
            if (request.state == State::Ready) {
                parsed = std::move(request.parsed);
                parsed_bytes -= parsed->upload_bytes;
            }
            request.state = State::Done;
        }
        ++progress.models_done;
        progress.bytes_done += request.file_bytes;
        if (parsed == nullptr) {
            ++progress.failed_count;
            load_errors.push_back(request.error);
            error = request.error;
            return nullptr;
        }
        std::unique_ptr<LoadedModel> loaded = UploadParsedModel(renderer, *parsed);
        const LoadedModel* result = loaded.get();
        models[request.name] = std::move(loaded);
        return result;
    }

    fs::path folder;
    // For an archive: name hash -> (offset, size). Files are read from it when asked for
    // (each read opens the file, so reads may come from several threads at once).
    std::map<std::uint64_t, std::pair<std::uint64_t, std::uint64_t>> archive_table;
    fs::path archive_path;
    bool is_archive = false;
    std::map<std::string, CompressedImage> images;
    std::map<std::string, TextureHandle> textures;
    std::map<std::string, std::unique_ptr<LoadedModel>> models;

    // Models requested by RequestModels, in the order asked. The loading threads change only
    // a request's state, parsed model and error, under requests_mutex; a deque keeps every
    // request where it is while more are added.
    Mutex requests_mutex;
    std::deque<Request> requests;
    std::map<std::string, size_t> request_index;
    size_t first_waiting = 0;  // no request before it waits
    size_t next_upload = 0;    // the first request not yet done; changed under the mutex
    std::uint64_t parsed_bytes = 0;
    std::atomic<bool> stopping{false};
    // Main thread only.
    ModelLoadProgress progress;
    std::vector<std::string> load_errors;
    int thread_count = 4;
    // Last, so that the threads stop first.
    std::vector<std::unique_ptr<BackgroundWorker>> workers;
};

AssetLibrary::AssetLibrary() : impl_(std::make_unique<Impl>()) {}
AssetLibrary::~AssetLibrary() = default;

bool AssetLibrary::Open(const char* path, std::string& error) {
    std::error_code ec;
    const int thread_count = impl_->thread_count;
    impl_ = std::make_unique<Impl>();
    impl_->thread_count = thread_count;
    if (fs::is_directory(path, ec)) {
        impl_->folder = path;
        return true;
    }
    // Only the header and the table are read now.
    std::ifstream file(path, std::ios::binary);
    char header[12] = {};
    if (!file.read(header, 12) || std::memcmp(header, "POLIPAK1", 8) != 0) {
        error = std::string(path) + ": neither a cooked folder nor an archive";
        return false;
    }
    const std::uint64_t archive_size = fs::file_size(path, ec);
    std::uint32_t count = 0;
    std::memcpy(&count, header + 8, 4);
    std::vector<std::uint64_t> table(static_cast<size_t>(count) * 3);
    if (12 + static_cast<std::uint64_t>(count) * 24 > archive_size ||
        !file.read(reinterpret_cast<char*>(table.data()), static_cast<std::streamsize>(table.size() * sizeof(std::uint64_t)))) {
        error = std::string(path) + ": the archive's table is cut short";
        return false;
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint64_t* entry = &table[static_cast<size_t>(i) * 3];
        if (entry[1] + entry[2] > archive_size) {
            error = std::string(path) + ": a file lies outside the archive";
            return false;
        }
        impl_->archive_table[entry[0]] = {entry[1], entry[2]};
    }
    impl_->archive_path = path;
    impl_->is_archive = true;
    return true;
}

bool AssetLibrary::ReadFile(const std::string& file_name, std::vector<std::uint8_t>& bytes) const {
    return impl_->ReadFile(file_name, bytes);
}

bool AssetLibrary::Exists(const std::string& name) const {
    if (impl_->is_archive) {
        return impl_->archive_table.count(HashName(name + ".ptex")) > 0 || impl_->archive_table.count(HashName(name + ".pmodel")) > 0;
    }
    std::error_code ec;
    return fs::exists(impl_->folder / (name + ".ptex"), ec) || fs::exists(impl_->folder / (name + ".pmodel"), ec);
}

const CompressedImage* AssetLibrary::LoadImage(const std::string& name, std::string& error) {
    const auto found = impl_->images.find(name);
    if (found != impl_->images.end()) {
        return &found->second;
    }
    std::vector<std::uint8_t> bytes;
    if (!ReadFile(name + ".ptex", bytes)) {
        error = "no cooked texture \"" + name + "\"";
        return nullptr;
    }
    CompressedImage image;
    if (!LoadCompressedImageFromMemory(bytes.data(), bytes.size(), image, error)) {
        error = name + ": " + error;
        return nullptr;
    }
    return &(impl_->images[name] = std::move(image));
}

TextureHandle AssetLibrary::LoadTexture(Renderer& renderer, const std::string& name, std::string& error) {
    const auto found = impl_->textures.find(name);
    if (found != impl_->textures.end()) {
        return found->second;
    }
    const CompressedImage* image = LoadImage(name, error);
    if (image == nullptr) {
        return {};
    }
    const TextureHandle texture = renderer.CreateTexture(*image);
    impl_->images.erase(name);  // the pixels now live on the graphics card
    return impl_->textures[name] = texture;
}

const LoadedModel* AssetLibrary::LoadModel(Renderer& renderer, const std::string& name, std::string& error) {
    const auto found = impl_->models.find(name);
    if (found != impl_->models.end()) {
        return found->second.get();
    }
    Impl& impl = *impl_;
    const auto requested = impl.request_index.find(name);
    if (requested == impl.request_index.end()) {
        ParsedModel parsed;
        if (!impl.Parse(name, parsed, error)) {
            return nullptr;
        }
        std::unique_ptr<LoadedModel> loaded = UploadParsedModel(renderer, parsed);
        const LoadedModel* result = loaded.get();
        impl.models[name] = std::move(loaded);
        return result;
    }
    // Requested and not uploaded yet: read here if no thread has begun it, otherwise wait
    // for the thread; then upload now, ahead of the requests before it.
    Impl::Request& request = impl.requests[requested->second];
    for (;;) {
        Impl::State state = Impl::State::Waiting;
        {
            MutexLock lock(impl.requests_mutex);
            state = request.state;
            if (state == Impl::State::Waiting) {
                request.state = Impl::State::Reading;
            }
        }
        if (state == Impl::State::Waiting) {
            impl.Read(requested->second, name);
        } else if (state == Impl::State::Reading) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        } else if (state == Impl::State::Done) {
            error = request.error;  // it failed before; a model that loaded is in `models`
            return nullptr;
        } else {
            return impl.Finish(renderer, request, error);
        }
    }
}

void AssetLibrary::SetLoadingThreadCount(int count) {
    impl_->thread_count = std::clamp(count, 1, 16);
}

void AssetLibrary::RequestModels(const std::vector<std::string>& names) {
    Impl& impl = *impl_;
    bool added = false;
    for (const std::string& name : names) {
        if (impl.request_index.count(name) > 0) {
            continue;
        }
        Impl::Request request;
        request.name = name;
        request.file_bytes = impl.FileSize(name + ".pmodel");
        ++impl.progress.model_count;
        impl.progress.byte_count += request.file_bytes;
        if (impl.models.count(name) > 0) {
            // Loaded before by LoadModel.
            request.state = Impl::State::Done;
            ++impl.progress.models_done;
            impl.progress.bytes_done += request.file_bytes;
        }
        MutexLock lock(impl.requests_mutex);
        impl.request_index[name] = impl.requests.size();
        impl.requests.push_back(std::move(request));
        added = true;
    }
    if (!added) {
        return;
    }
    while (static_cast<int>(impl.workers.size()) < impl.thread_count) {
        impl.workers.push_back(std::make_unique<BackgroundWorker>("model loader"));
    }
    Impl* shared = impl_.get();
    for (std::unique_ptr<BackgroundWorker>& worker : impl.workers) {
        worker->Push(0, [shared] {
            shared->ReadRequests();
            return BackgroundWorker::Finish{};
        });
    }
}

ModelLoadProgress AssetLibrary::GetLoadProgress() const {
    return impl_->progress;
}

const std::vector<std::string>& AssetLibrary::GetLoadErrors() const {
    return impl_->load_errors;
}

std::uint64_t AssetLibrary::UploadLoadedModels(Renderer& renderer, std::uint64_t max_bytes) {
    Impl& impl = *impl_;
    std::uint64_t sent = 0;
    int uploaded = 0;
    for (;;) {
        Impl::Request* request = nullptr;
        Impl::State state = Impl::State::Waiting;
        std::uint64_t bytes = 0;
        {
            MutexLock lock(impl.requests_mutex);
            if (impl.next_upload == impl.requests.size()) {
                break;
            }
            request = &impl.requests[impl.next_upload];
            state = request->state;
            if (state == Impl::State::Ready) {
                bytes = request->parsed->upload_bytes;
            }
        }
        if (state == Impl::State::Waiting || state == Impl::State::Reading) {
            break;  // the next in line is not read yet: later ones wait, to keep the order
        }
        if (state == Impl::State::Ready) {
            if (uploaded > 0 && sent + bytes > max_bytes) {
                break;
            }
            sent += bytes;
            ++uploaded;
        }
        if (state != Impl::State::Done) {
            std::string ignored;
            impl.Finish(renderer, *request, ignored);
        }
        MutexLock lock(impl.requests_mutex);
        ++impl.next_upload;
    }
    for (std::unique_ptr<BackgroundWorker>& worker : impl.workers) {
        worker->RunFinished();
    }
    return sent;
}

bool AssetLibrary::FinishLoading(Renderer& renderer) {
    while (!GetLoadProgress().IsDone()) {
        if (UploadLoadedModels(renderer, ~std::uint64_t{0}) == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    return impl_->progress.failed_count == 0;
}

const LoadedModel* AssetLibrary::FindModel(const std::string& name) const {
    const auto found = impl_->models.find(name);
    return found != impl_->models.end() ? found->second.get() : nullptr;
}

MeshLodGroup MakeMeshLodGroup(const LoadedModel& model, int instance, const std::vector<float>& distances) {
    MeshLodGroup group;
    if (instance < 0 || static_cast<size_t>(instance) >= model.model.instances.size() || distances.empty()) {
        return group;
    }
    const auto distance_at = [&distances](size_t level) { return distances[level]; };
    const ModelInstance& full = model.model.instances[static_cast<size_t>(instance)];
    group.levels.push_back({model.render.meshes[static_cast<size_t>(full.mesh_index)], distance_at(0)});
    for (size_t lod = 0; lod < model.lod_models.size() && lod + 1 < distances.size() &&
                         group.levels.size() < static_cast<size_t>(kMaxMeshLods);
         ++lod) {
        const Model& simpler = model.lod_models[lod];
        const auto found = std::find_if(simpler.instances.begin(), simpler.instances.end(),
                                        [&full](const ModelInstance& candidate) { return candidate.node_name == full.node_name; });
        if (found == simpler.instances.end()) {
            group.levels.back().distance = distance_at(lod + 1);
            continue;
        }
        group.levels.push_back({model.lod_meshes[lod][static_cast<size_t>(found->mesh_index)], distance_at(lod + 1)});
    }
    return group;
}

} // namespace poligon
