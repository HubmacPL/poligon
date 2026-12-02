// Loading cooked assets by name, from cooked folders or archives (AssetLibrary).
#include "poligon/assets/assets.h"

#include <atomic>
#include <chrono>
#include <deque>
#include <thread>

#include "poligon/core/fatal_error.h"
#include "poligon/core/worker.h"
#include "poligon/render/impostor.h"
#include "poligon/render/shader_package.h"
#include "../asset_format.h"

namespace poligon {

using namespace asset_format;

namespace {

// A model read and unpacked, not yet on the graphics card. Made on any thread.
struct ParsedModel {
    std::unique_ptr<LoadedModel> loaded;
    int version = 0;
    // Version 6: the shared textures the model uses and, for each material's five slots, an
    // index into them (-1: none).
    std::vector<std::string> texture_names;
    std::vector<std::int32_t> texture_slots;
    // Versions 2 to 5: the images inside the file, `slots` per material.
    size_t slots = 0;
    std::vector<CompressedImage> images;
    std::vector<bool> present;
    bool has_impostor = false;
    Impostor impostor_shape;
    CompressedImage impostor_color;
    CompressedImage impostor_normal;
    bool has_impostor_custom = false;
    CompressedImage impostor_custom;  // version 8: the materials' MaterialCustom
    // What UploadParsedModel sends: image levels, vertices, indices, skin (shared textures
    // not included: they are counted where they are read).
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
    const int version = GetModelFileVersion(bytes.data(), bytes.size());
    if (version == 0) {
        error = name + ": not a poligon model file";
        return false;
    }
    parsed.version = version;
    parsed.loaded = std::make_unique<LoadedModel>();
    LoadedModel& loaded = *parsed.loaded;
    Reader reader(bytes.data() + GetModelFileHeaderLength(), bytes.size() - GetModelFileHeaderLength());
    const std::string broken = name + ": the model file is broken";
    ModelFileHead head;
    if (version >= 6 && !ReadModelFileHead(reader, head)) {
        error = broken;
        return false;
    }
    parsed.texture_names = std::move(head.textures);
    std::vector<std::uint8_t> animation_archive;
    if (!ReadModelData(reader, loaded.model, version) || !reader.Array(animation_archive)) {
        error = broken;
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
    if (version >= 6) {
        if (!reader.Array(parsed.texture_slots) || parsed.texture_slots.size() != loaded.model.materials.size() * kModelImageSlots) {
            error = broken;
            return false;
        }
        for (const std::int32_t index : parsed.texture_slots) {
            if (index < -1 || index >= static_cast<std::int32_t>(parsed.texture_names.size())) {
                error = broken;
                return false;
            }
        }
    } else {
        parsed.slots = version >= 3 ? kModelImageSlots : 4;
        parsed.images.resize(loaded.model.materials.size() * parsed.slots);
        parsed.present.assign(parsed.images.size(), false);
        for (size_t i = 0; i < parsed.images.size(); ++i) {
            std::uint8_t has = 0;
            if (!reader.Raw(has) || (has != 0 && !ReadImage(reader, parsed.images[i]))) {
                error = broken;
                return false;
            }
            parsed.present[i] = has != 0;
        }
    }
    std::uint32_t lod_count = 0;
    if (!reader.Raw(lod_count) || lod_count > 8) {
        error = broken;
        return false;
    }
    loaded.lod_models.resize(lod_count);
    for (Model& lod : loaded.lod_models) {
        if (!ReadModelData(reader, lod, version)) {
            error = broken;
            return false;
        }
    }
    std::uint8_t has_impostor = 0;
    if (!reader.Raw(has_impostor) ||
        (has_impostor != 0 &&
         (!reader.Raw(parsed.impostor_shape.frames_per_side) || !reader.Raw(parsed.impostor_shape.center) ||
          !reader.Raw(parsed.impostor_shape.radius) || !ReadImage(reader, parsed.impostor_color) ||
          !ReadImage(reader, parsed.impostor_normal)))) {
        error = broken;
        return false;
    }
    parsed.has_impostor = has_impostor != 0;
    if (parsed.has_impostor && version >= 8) {
        std::uint8_t has_custom = 0;
        if (!reader.Raw(has_custom) || (has_custom != 0 && !ReadImage(reader, parsed.impostor_custom))) {
            error = broken;
            return false;
        }
        // Version 8's third picture had four of the material's values; now two are the engine's.
        parsed.has_impostor_custom = has_custom != 0 && version >= 9;
    }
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
                        error = broken;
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
        parsed.upload_bytes += CountImageBytes(parsed.impostor_color) + CountImageBytes(parsed.impostor_normal) +
                               (parsed.has_impostor_custom ? CountImageBytes(parsed.impostor_custom) : 0);
    }
    return true;
}

// Sends a parsed model to the graphics card (main thread only): meshes and materials as
// UploadModel makes them, then the textures, the simpler levels and the impostor. `shared`:
// the handles of parsed.texture_names, on the card already; the images inside older files
// become textures here, put in `own`.
std::unique_ptr<LoadedModel> UploadParsedModel(Renderer& renderer, ParsedModel& parsed, const std::vector<TextureHandle>& shared,
                                               std::vector<TextureHandle>& own, const std::vector<MaterialShaderHandle>& shaders) {
    std::unique_ptr<LoadedModel> loaded = std::move(parsed.loaded);
    loaded->render = UploadModel(renderer, loaded->model);
    for (size_t m = 0; m < loaded->render.materials.size(); ++m) {
        Material& material = loaded->render.materials[m];
        TextureHandle* textures[kModelImageSlots] = {&material.texture, &material.normal_texture, &material.orm_texture,
                                                     &material.emissive_texture, &material.occlusion_texture};
        for (size_t slot = 0; slot < kModelImageSlots; ++slot) {
            if (parsed.version >= 6) {
                const std::int32_t index = parsed.texture_slots[m * kModelImageSlots + slot];
                if (index >= 0) {
                    *textures[slot] = shared[static_cast<size_t>(index)];
                }
                continue;
            }
            const size_t image = m * parsed.slots + slot;
            if (slot < parsed.slots && parsed.present[image]) {
                *textures[slot] = renderer.CreateTexture(parsed.images[image]);
                own.push_back(*textures[slot]);
            }
        }
        // A material shader (version 7): its parameters and textures by name, as cooked.
        if (m < shaders.size() && shaders[m].id != 0) {
            const ModelMaterial& source = loaded->model.materials[m];
            material.SetShader(shaders[m]);
            for (const ModelMaterial::ShaderParameterValue& parameter : source.shader_parameters) {
                material.SetParameterWords(parameter.name.c_str(), parameter.words.data(), static_cast<int>(parameter.words.size()));
            }
            for (const ModelMaterial::ShaderTextureValue& texture : source.shader_textures) {
                if (texture.texture >= 0 && static_cast<size_t>(texture.texture) < shared.size()) {
                    material.SetTexture(texture.name.c_str(), shared[static_cast<size_t>(texture.texture)]);
                }
            }
        }
    }
    for (const Model& lod : loaded->lod_models) {
        std::vector<MeshHandle> meshes;
        for (const ModelMesh& mesh : lod.meshes) {
            const int vertex_count = static_cast<int>(mesh.vertices.size());
            const int index_count = static_cast<int>(mesh.indices.size());
            // The cooker keeps the extra stream only where a material's shader reads it.
            if (mesh.skin.empty()) {
                meshes.push_back(mesh.extra.empty()
                                     ? renderer.CreateMesh(mesh.vertices.data(), vertex_count, mesh.indices.data(), index_count)
                                     : renderer.CreateMesh(mesh.vertices.data(), mesh.extra.data(), vertex_count, mesh.indices.data(),
                                                           index_count));
            } else {
                meshes.push_back(mesh.extra.empty() ? renderer.CreateSkinnedMesh(mesh.vertices.data(), mesh.skin.data(), vertex_count,
                                                                                 mesh.indices.data(), index_count)
                                                    : renderer.CreateSkinnedMesh(mesh.vertices.data(), mesh.skin.data(), mesh.extra.data(),
                                                                                 vertex_count, mesh.indices.data(), index_count));
            }
        }
        loaded->lod_meshes.push_back(std::move(meshes));
    }
    if (parsed.has_impostor) {
        // Version 2 files hold impostors baked before occlusion went into the normal's alpha.
        loaded->impostor = renderer.CreateImpostor(parsed.impostor_color, parsed.impostor_normal,
                                                   parsed.impostor_shape.frames_per_side, parsed.impostor_shape.center,
                                                   parsed.impostor_shape.radius, parsed.version >= 3,
                                                   parsed.has_impostor_custom ? &parsed.impostor_custom : nullptr);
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
        // The shared textures the model needs, from its folder's index when it is requested,
        // and those its file names besides, found when it is read (a folder without an index,
        // or one changed since); the bytes of the textures this request brought into the
        // count (ModelLoadProgress).
        std::vector<std::string> textures;
        std::vector<std::string> late_textures;
        std::uint64_t texture_bytes = 0;
        State state = State::Waiting;
        std::unique_ptr<ParsedModel> parsed;
        std::string error;
    };

    // A texture that models share. It is read by the first loading thread (or LoadModel)
    // that needs it, sent to the graphics card with the first model that uses it, and
    // forgotten (destroyed if on the card) once no loaded model uses it and no model waiting
    // to load needs it.
    enum class TextureState { Unread, Reading, Read, Failed, OnCard };
    struct SharedTexture {
        TextureState state = TextureState::Unread;
        CompressedImage image;  // while Read
        std::uint64_t image_bytes = 0;
        std::string error;  // when Failed
        TextureHandle handle;  // when OnCard
        int users = 0;    // loaded models that use it
        int waiting = 0;  // models requested, or being loaded by LoadModel, that need it
    };

    // A cooked folder or an archive.
    struct Source {
        fs::path folder;
        // For an archive: name hash -> (offset, size). Files are read from it when asked for
        // (each read opens the file, so reads may come from several threads at once).
        std::map<std::uint64_t, std::pair<std::uint64_t, std::uint64_t>> archive_table;
        fs::path archive_path;
        bool is_archive = false;
        // The source's model texture index (kModelTextureIndex), when it has one.
        ModelTextureIndex index;
    };

    // What a loaded model holds besides its LoadedModel: the shared textures it uses and the
    // textures of its own (older files).
    struct ModelTextures {
        std::vector<std::string> shared;
        std::vector<TextureHandle> own;
    };

    ~Impl() {
        // The loading threads read the requests: they stop before anything else goes.
        stopping = true;
        workers.clear();
    }

    // Safe from any thread: an archive is opened anew for every read.
    static bool ReadFromSource(const Source& source, const std::string& file_name, std::vector<std::uint8_t>& bytes) {
        if (source.is_archive) {
            const auto found = source.archive_table.find(HashName(file_name));
            if (found == source.archive_table.end()) {
                return false;
            }
            std::ifstream file(source.archive_path, std::ios::binary);
            bytes.resize(static_cast<size_t>(found->second.second));
            file.seekg(static_cast<std::streamoff>(found->second.first));
            return static_cast<bool>(file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())));
        }
        return ReadFileBytes(source.folder / file_name, bytes);
    }

    bool ReadFile(const std::string& file_name, std::vector<std::uint8_t>& bytes) const {
        for (const Source& source : sources) {
            if (ReadFromSource(source, file_name, bytes)) {
                return true;
            }
        }
        bytes.clear();
        return false;
    }

    // The textures a model needs by the first source's index that lists it (none listed: an
    // empty list; the loading thread finds them in the file).
    const std::vector<IndexedTexture>* FindIndexedTextures(const std::string& name) const {
        for (const Source& source : sources) {
            const auto found = source.index.find(name);
            if (found != source.index.end()) {
                return &found->second;
            }
        }
        return nullptr;
    }

    std::uint64_t FileSize(const std::string& file_name) const {
        for (const Source& source : sources) {
            if (source.is_archive) {
                const auto found = source.archive_table.find(HashName(file_name));
                if (found != source.archive_table.end()) {
                    return found->second.second;
                }
                continue;
            }
            std::error_code ec;
            const std::uintmax_t size = fs::file_size(source.folder / file_name, ec);
            if (!ec) {
                return static_cast<std::uint64_t>(size);
            }
        }
        return 0;
    }

    bool FindFileOnDisk(const std::string& file_name, std::string& path, std::uint64_t& offset, std::uint64_t& size) const {
        for (const Source& source : sources) {
            if (source.is_archive) {
                const auto found = source.archive_table.find(HashName(file_name));
                if (found != source.archive_table.end()) {
                    path = source.archive_path.string();
                    offset = found->second.first;
                    size = found->second.second;
                    return true;
                }
                continue;
            }
            std::error_code ec;
            const std::uintmax_t file_size = fs::file_size(source.folder / file_name, ec);
            if (!ec) {
                path = (source.folder / file_name).string();
                offset = 0;
                size = static_cast<std::uint64_t>(file_size);
                return true;
            }
        }
        return false;
    }

    bool HasFile(const std::string& file_name) const {
        for (const Source& source : sources) {
            std::error_code ec;
            if (source.is_archive ? source.archive_table.count(HashName(file_name)) > 0 : fs::exists(source.folder / file_name, ec)) {
                return true;
            }
        }
        return false;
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

    // --- Shared textures; the functions named ...Locked expect requests_mutex held ---

    // Notes that a model about to load needs these textures. Returns those that were not known
    // yet (neither on the card nor needed by another model).
    std::vector<std::string> AddWaiting(const std::vector<std::string>& names) {
        std::vector<std::string> unknown;
        MutexLock lock(requests_mutex);
        for (const std::string& name : names) {
            const auto [found, inserted] = shared_textures.try_emplace(name);
            ++found->second.waiting;
            if (inserted) {
                unknown.push_back(name);
            }
        }
        return unknown;
    }

    // Forgets a texture that no loaded model uses and no model waits for (one on the card is
    // destroyed: only the main thread, which passes the renderer, can find one there).
    void DropIfUnusedLocked(const std::string& name, Renderer* renderer) {
        const auto found = shared_textures.find(name);
        if (found == shared_textures.end()) {
            return;
        }
        SharedTexture& texture = found->second;
        if (texture.users > 0 || texture.waiting > 0 || texture.state == TextureState::Reading) {
            return;
        }
        if (texture.state == TextureState::Read) {
            parsed_bytes -= texture.image_bytes;
        } else if (texture.state == TextureState::OnCard) {
            renderer->DestroyTexture(texture.handle);
        }
        shared_textures.erase(found);
    }

    // Main thread: a model that needed these textures is loaded or has failed.
    void ReleaseWaiting(Renderer& renderer, const std::vector<std::string>& names) {
        MutexLock lock(requests_mutex);
        for (const std::string& name : names) {
            const auto found = shared_textures.find(name);
            if (found != shared_textures.end()) {
                --found->second.waiting;
                DropIfUnusedLocked(name, &renderer);
            }
        }
    }

    // Reads the textures of `names` that nobody has begun reading, on any thread; those that
    // another thread reads are left to it.
    void ReadTextures(const std::vector<std::string>& names) {
        for (const std::string& name : names) {
            {
                MutexLock lock(requests_mutex);
                SharedTexture& texture = shared_textures[name];
                if (texture.state != TextureState::Unread) {
                    continue;
                }
                texture.state = TextureState::Reading;
            }
            std::vector<std::uint8_t> bytes;
            CompressedImage image;
            std::string error;
            bool ok = ReadFile(name + ".ptex", bytes);
            if (!ok) {
                error = "no cooked texture \"" + name + "\"";
            } else if (!LoadCompressedImageFromMemory(bytes.data(), bytes.size(), image, error)) {
                ok = false;
                error = name + ": " + error;
            }
            MutexLock lock(requests_mutex);
            SharedTexture& texture = shared_textures[name];
            if (ok) {
                texture.image_bytes = CountImageBytes(image);
                texture.image = std::move(image);
                texture.state = TextureState::Read;
                parsed_bytes += texture.image_bytes;
            } else {
                texture.error = error;
                texture.state = TextureState::Failed;
            }
            DropIfUnusedLocked(name, nullptr);
        }
    }

    // Whether every texture of `names` is read (or failed, or on the card already).
    bool TexturesReadyLocked(const std::vector<std::string>& names) {
        for (const std::string& name : names) {
            const auto found = shared_textures.find(name);
            if (found == shared_textures.end() || found->second.state == TextureState::Unread ||
                found->second.state == TextureState::Reading) {
                return false;
            }
        }
        return true;
    }

    // The bytes uploading a model would send for these textures (those read, not on the card).
    std::uint64_t TextureBytesToSendLocked(const std::vector<std::string>& names) {
        std::uint64_t bytes = 0;
        for (const std::string& name : names) {
            const auto found = shared_textures.find(name);
            if (found != shared_textures.end() && found->second.state == TextureState::Read) {
                bytes += found->second.image_bytes;
            }
        }
        return bytes;
    }

    void WaitForTextures(const std::vector<std::string>& names) {
        for (;;) {
            {
                MutexLock lock(requests_mutex);
                if (TexturesReadyLocked(names)) {
                    return;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    // Main thread: a material shader by name (NAME.pshader), made once.
    MaterialShaderHandle LoadMaterialShader(Renderer& renderer, const std::string& name, std::string& error) {
        const auto found = material_shaders.find(name);
        if (found != material_shaders.end()) {
            return found->second;
        }
        std::vector<std::uint8_t> bytes;
        if (!ReadFile(name + ".pshader", bytes)) {
            error = "no cooked material shader \"" + name + "\"";
            return MaterialShaderHandle{};
        }
        ShaderPackage package;
        if (!ParseShaderPackage(bytes.data(), bytes.size(), package, error)) {
            error = name + ": " + error;
            return MaterialShaderHandle{};
        }
        const MaterialShaderHandle handle = renderer.CreateMaterialShader(package, error);
        if (handle.id == 0) {
            error = name + ": " + error;
            return handle;
        }
        material_shaders[name] = handle;
        return handle;
    }
    std::map<std::string, MaterialShaderHandle> material_shaders;

    bool ReloadMaterialShader(Renderer& renderer, const std::string& name, std::string& error) {
        const auto found = material_shaders.find(name);
        if (found == material_shaders.end()) {
            return true;
        }
        std::vector<std::uint8_t> bytes;
        ShaderPackage package;
        if (!ReadFile(name + ".pshader", bytes)) {
            error = "no cooked material shader \"" + name + "\"";
            return false;
        }
        if (!ParseShaderPackage(bytes.data(), bytes.size(), package, error)) {
            error = name + ": " + error;
            return false;
        }
        const MaterialShaderHandle shader = found->second;
        const ShaderPackage before = *shader.package;
        if (!renderer.ReplaceMaterialShader(shader, package, error)) {
            return false;
        }
        for (auto& [model_name, model] : models) {
            for (Material& material : model->render.materials) {
                if (material.shader.id == shader.id && material.shader_values != nullptr) {
                    KeepShaderValues(before, material);
                }
            }
        }
        return true;
    }

    // Values set before the shader was exchanged, put where they are now.
    static void KeepShaderValues(const ShaderPackage& before, Material& material) {
        const MaterialShaderValues old = *material.shader_values;
        const MaterialShaderHandle shader = material.shader;
        material.SetShader(shader);
        for (const ShaderParameter& parameter : before.parameters.parameters) {
            const ShaderParameter* now = shader.package->FindParameter(parameter.name);
            const int count = parameter.rows * parameter.columns;
            const size_t word = parameter.offset / 4;
            if (now == nullptr || now->type != parameter.type || parameter.array_count > 0 || now->array_count > 0 || parameter.rows > 1 || now->rows > 1 ||
                count != now->columns || word >= 64 || ((old.parameters_set >> word) & 1u) == 0) {
                continue;
            }
            std::uint32_t words[4] = {};
            std::memcpy(words, old.parameters.data() + parameter.offset, static_cast<size_t>(count) * 4);
            material.SetParameterWords(parameter.name.c_str(), words, count);
        }
        for (const ShaderTexture& texture : before.textures) {
            const ShaderTexture* now = shader.package->FindTexture(texture.name);
            if (now != nullptr && now->vertex == texture.vertex) {
                material.SetTexture(texture.name.c_str(), texture.vertex ? old.vertex_textures[texture.slot] : old.textures[texture.slot]);
            }
        }
    }

    // Main thread: sends a parsed model and the textures it uses that are not on the card yet,
    // in the order the model names them (so handles follow the order of uploads). nullptr
    // with `error` set when one of its textures failed.
    const LoadedModel* Upload(Renderer& renderer, const std::string& name, ParsedModel& parsed, std::string& error) {
        std::vector<SharedTexture*> used;
        {
            MutexLock lock(requests_mutex);
            for (const std::string& texture_name : parsed.texture_names) {
                SharedTexture& texture = shared_textures.at(texture_name);
                if (texture.state == TextureState::Failed) {
                    error = name + ": " + texture.error;
                    return nullptr;
                }
                used.push_back(&texture);
            }
        }
        std::vector<TextureHandle> handles;
        for (SharedTexture* texture : used) {
            // Only the main thread changes a texture that is read; std::map keeps its place.
            if (texture->state == TextureState::Read) {
                const TextureHandle handle = renderer.CreateTexture(texture->image);
                MutexLock lock(requests_mutex);
                texture->handle = handle;
                texture->state = TextureState::OnCard;
                texture->image = CompressedImage{};
                parsed_bytes -= texture->image_bytes;
            }
            MutexLock lock(requests_mutex);
            ++texture->users;
            handles.push_back(texture->handle);
        }
        // The material shaders its materials name, made once for the library.
        std::vector<MaterialShaderHandle> shaders;
        for (const ModelMaterial& material : parsed.loaded->model.materials) {
            MaterialShaderHandle shader;
            if (!material.shader.empty()) {
                std::string shader_error;
                shader = LoadMaterialShader(renderer, material.shader, shader_error);
                if (shader.id == 0) {
                    error = name + ": material \"" + material.name + "\": " + shader_error;
                    return nullptr;
                }
            }
            shaders.push_back(shader);
        }
        ModelTextures& owned = model_textures[name];
        owned.shared = parsed.texture_names;
        std::unique_ptr<LoadedModel> loaded = UploadParsedModel(renderer, parsed, handles, owned.own, shaders);
        const LoadedModel* result = loaded.get();
        models[name] = std::move(loaded);
        return result;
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

    // Reads a requested model and the textures it needs that nobody reads yet.
    void Read(size_t index, const std::string& name) {
        auto parsed = std::make_unique<ParsedModel>();
        std::string error;
        const bool ok = Parse(name, *parsed, error);
        std::vector<std::string> late;
        std::uint64_t late_bytes = 0;
        if (ok) {
            // Textures the index did not list for it: needed from now on, and counted.
            std::vector<std::string> registered;
            {
                MutexLock lock(requests_mutex);
                registered = requests[index].textures;
            }
            for (const std::string& texture : parsed->texture_names) {
                if (std::find(registered.begin(), registered.end(), texture) == registered.end()) {
                    late.push_back(texture);
                }
            }
            for (const std::string& unknown : AddWaiting(late)) {
                late_bytes += FileSize(unknown + ".ptex");
            }
            ReadTextures(parsed->texture_names);
        }
        MutexLock lock(requests_mutex);
        Request& request = requests[index];
        request.late_textures = std::move(late);
        request.texture_bytes += late_bytes;
        discovered_bytes += late_bytes;
        if (ok) {
            parsed_bytes += parsed->upload_bytes;
            request.parsed = std::move(parsed);
            request.state = State::Ready;
        } else {
            request.error = error;
            request.state = State::Failed;
        }
    }

    // Main thread: a request that is ready (its textures read too) or failed becomes a loaded
    // model or an error.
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
        progress.bytes_done += request.file_bytes + request.texture_bytes;
        const LoadedModel* result = nullptr;
        if (parsed != nullptr) {
            result = Upload(renderer, request.name, *parsed, request.error);
        }
        ReleaseWaiting(renderer, request.textures);
        ReleaseWaiting(renderer, request.late_textures);
        if (result == nullptr) {
            ++progress.failed_count;
            load_errors.push_back(request.error);
            error = request.error;
        }
        return result;
    }

    std::vector<Source> sources;
    std::map<std::string, CompressedImage> images;
    std::map<std::string, TextureHandle> textures;
    std::map<std::string, std::unique_ptr<LoadedModel>> models;
    std::map<std::string, ModelTextures> model_textures;  // main thread only, like `models`

    // Models requested by RequestModels, in the order asked. The loading threads change only
    // a request's state, parsed model and error, and the shared textures, under
    // requests_mutex; a deque keeps every request where it is while more are added.
    Mutex requests_mutex;
    std::deque<Request> requests;
    std::map<std::string, size_t> request_index;
    size_t first_waiting = 0;  // no request before it waits
    size_t next_upload = 0;    // the first request not yet done; changed under the mutex
    std::uint64_t parsed_bytes = 0;  // read and waiting for the card: models and textures
    std::map<std::string, SharedTexture> shared_textures;
    // Texture bytes found by the loading threads, not in the index (ModelLoadProgress::byte_count).
    std::uint64_t discovered_bytes = 0;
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
    return Open(std::vector<std::string>{path}, error);
}

bool AssetLibrary::Open(const std::vector<std::string>& paths, std::string& error) {
    const int thread_count = impl_->thread_count;
    impl_ = std::make_unique<Impl>();
    impl_->thread_count = thread_count;
    for (const std::string& path : paths) {
        Impl::Source source;
        std::error_code ec;
        if (fs::is_directory(path, ec)) {
            source.folder = path;
            impl_->sources.push_back(std::move(source));
            continue;
        }
        // Only the header and the table are read now.
        std::ifstream file(path, std::ios::binary);
        char header[12] = {};
        if (!file.read(header, 12) || std::memcmp(header, "POLIPAK1", 8) != 0) {
            error = path + ": neither a cooked folder nor an archive";
            impl_->sources.clear();
            return false;
        }
        const std::uint64_t archive_size = fs::file_size(path, ec);
        std::uint32_t count = 0;
        std::memcpy(&count, header + 8, 4);
        std::vector<std::uint64_t> table(static_cast<size_t>(count) * 3);
        if (12 + static_cast<std::uint64_t>(count) * 24 > archive_size ||
            !file.read(reinterpret_cast<char*>(table.data()), static_cast<std::streamsize>(table.size() * sizeof(std::uint64_t)))) {
            error = path + ": the archive's table is cut short";
            impl_->sources.clear();
            return false;
        }
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::uint64_t* entry = &table[static_cast<size_t>(i) * 3];
            if (entry[1] + entry[2] > archive_size) {
                error = path + ": a file lies outside the archive";
                impl_->sources.clear();
                return false;
            }
            source.archive_table[entry[0]] = {entry[1], entry[2]};
        }
        source.archive_path = path;
        source.is_archive = true;
        impl_->sources.push_back(std::move(source));
    }
    for (Impl::Source& source : impl_->sources) {
        std::vector<std::uint8_t> bytes;
        if (Impl::ReadFromSource(source, kModelTextureIndex, bytes) &&
            !ParseModelTextureIndex(std::string(bytes.begin(), bytes.end()), source.index)) {
            source.index.clear();  // broken: the loading threads find the textures in the files
        }
    }
    return true;
}

bool AssetLibrary::ReadFile(const std::string& file_name, std::vector<std::uint8_t>& bytes) const {
    return impl_->ReadFile(file_name, bytes);
}

bool AssetLibrary::FindFileOnDisk(const std::string& file_name, std::string& path, std::uint64_t& offset, std::uint64_t& size) const {
    return impl_->FindFileOnDisk(file_name, path, offset, size);
}

MaterialShaderHandle AssetLibrary::LoadMaterialShader(Renderer& renderer, const std::string& name, std::string& error) {
    return impl_->LoadMaterialShader(renderer, name, error);
}

bool AssetLibrary::ReloadMaterialShader(Renderer& renderer, const std::string& name, std::string& error) {
    return impl_->ReloadMaterialShader(renderer, name, error);
}

bool AssetLibrary::Exists(const std::string& name) const {
    return impl_->HasFile(name + ".ptex") || impl_->HasFile(name + ".pmodel");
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
        // Its textures: read here, or by the loading thread that has begun one.
        impl.AddWaiting(parsed.texture_names);
        impl.ReadTextures(parsed.texture_names);
        impl.WaitForTextures(parsed.texture_names);
        const LoadedModel* result = impl.Upload(renderer, name, parsed, error);
        impl.ReleaseWaiting(renderer, parsed.texture_names);
        return result;
    }
    // Requested and not uploaded yet: read here if no thread has begun it, otherwise wait
    // for the thread; then upload now, ahead of the requests before it.
    Impl::Request& request = impl.requests[requested->second];
    for (;;) {
        Impl::State state = Impl::State::Waiting;
        bool textures_ready = true;
        {
            MutexLock lock(impl.requests_mutex);
            state = request.state;
            if (state == Impl::State::Waiting) {
                request.state = Impl::State::Reading;
            } else if (state == Impl::State::Ready) {
                textures_ready = impl.TexturesReadyLocked(request.parsed->texture_names);
            }
        }
        if (state == Impl::State::Waiting) {
            impl.Read(requested->second, name);
        } else if (state == Impl::State::Reading || !textures_ready) {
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
        if (impl.models.count(name) > 0) {
            // Loaded before by LoadModel.
            request.state = Impl::State::Done;
            ++impl.progress.models_done;
            impl.progress.bytes_done += request.file_bytes;
        } else if (const std::vector<IndexedTexture>* indexed = impl.FindIndexedTextures(name)) {
            for (const IndexedTexture& texture : *indexed) {
                request.textures.push_back(texture.name);
            }
            const std::vector<std::string> unknown = impl.AddWaiting(request.textures);
            for (const IndexedTexture& texture : *indexed) {
                if (std::find(unknown.begin(), unknown.end(), texture.name) != unknown.end()) {
                    request.texture_bytes += texture.file_bytes;
                }
            }
        }
        ++impl.progress.model_count;
        impl.progress.byte_count += request.file_bytes + request.texture_bytes;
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
    ModelLoadProgress progress = impl_->progress;
    MutexLock lock(impl_->requests_mutex);
    progress.byte_count += impl_->discovered_bytes;
    return progress;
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
                if (!impl.TexturesReadyLocked(request->parsed->texture_names)) {
                    break;  // another thread still reads one of its textures
                }
                bytes = request->parsed->upload_bytes + impl.TextureBytesToSendLocked(request->parsed->texture_names);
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

bool AssetLibrary::UnloadModel(Renderer& renderer, const std::string& name) {
    Impl& impl = *impl_;
    const auto found = impl.models.find(name);
    if (found == impl.models.end()) {
        return false;
    }
    const auto requested = impl.request_index.find(name);
    if (requested != impl.request_index.end()) {
        {
            MutexLock lock(impl.requests_mutex);
            if (impl.requests[requested->second].state != Impl::State::Done) {
                FatalError("AssetLibrary::UnloadModel: the model is requested and not uploaded yet; finish loading first");
            }
        }
        impl.request_index.erase(requested);  // so that it can be requested again
    }
    LoadedModel& model = *found->second;
    for (const MeshHandle mesh : model.render.meshes) {
        renderer.DestroyMesh(mesh);
    }
    for (const std::vector<MeshHandle>& level : model.lod_meshes) {
        for (const MeshHandle mesh : level) {
            renderer.DestroyMesh(mesh);
        }
    }
    if (model.impostor.id != 0) {
        renderer.DestroyImpostor(model.impostor);
    }
    const auto owned = impl.model_textures.find(name);
    if (owned != impl.model_textures.end()) {
        for (const TextureHandle texture : owned->second.own) {
            renderer.DestroyTexture(texture);
        }
        MutexLock lock(impl.requests_mutex);
        for (const std::string& texture_name : owned->second.shared) {
            --impl.shared_textures.at(texture_name).users;
            impl.DropIfUnusedLocked(texture_name, &renderer);
        }
    }
    if (owned != impl.model_textures.end()) {
        impl.model_textures.erase(owned);
    }
    impl.models.erase(found);
    return true;
}

bool AssetLibrary::UnloadTexture(Renderer& renderer, const std::string& name) {
    const bool had_image = impl_->images.erase(name) > 0;
    const auto found = impl_->textures.find(name);
    if (found == impl_->textures.end()) {
        return had_image;
    }
    renderer.DestroyTexture(found->second);
    impl_->textures.erase(found);
    return true;
}

ModelTextureStats AssetLibrary::GetModelTextureStats() const {
    ModelTextureStats stats;
    MutexLock lock(impl_->requests_mutex);
    for (const auto& [name, texture] : impl_->shared_textures) {
        if (texture.state != Impl::TextureState::OnCard || texture.users == 0) {
            continue;
        }
        ++stats.texture_count;
        stats.bytes += texture.image_bytes;
        stats.uses += texture.users;
        stats.bytes_as_copies += texture.image_bytes * static_cast<std::uint64_t>(texture.users);
    }
    return stats;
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
