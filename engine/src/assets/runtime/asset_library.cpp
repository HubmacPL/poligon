// Loading cooked assets by name, from a cooked folder or an archive (AssetLibrary).
#include "poligon/assets/assets.h"

#include "poligon/render/impostor.h"
#include "../asset_format.h"

namespace poligon {

using namespace asset_format;

struct AssetLibrary::Impl {
    fs::path folder;
    // For an archive: name hash -> (offset, size). Files are read from it when asked for
    // (each read opens the file, so reads may come from several threads at once).
    std::map<std::uint64_t, std::pair<std::uint64_t, std::uint64_t>> archive_table;
    fs::path archive_path;
    bool is_archive = false;
    std::map<std::string, CompressedImage> images;
    std::map<std::string, TextureHandle> textures;
    std::map<std::string, std::unique_ptr<LoadedModel>> models;
};

AssetLibrary::AssetLibrary() : impl_(std::make_unique<Impl>()) {}
AssetLibrary::~AssetLibrary() = default;

bool AssetLibrary::Open(const char* path, std::string& error) {
    std::error_code ec;
    impl_ = std::make_unique<Impl>();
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
    if (impl_->is_archive) {
        const auto found = impl_->archive_table.find(HashName(file_name));
        if (found == impl_->archive_table.end()) {
            return false;
        }
        std::ifstream file(impl_->archive_path, std::ios::binary);
        bytes.resize(static_cast<size_t>(found->second.second));
        file.seekg(static_cast<std::streamoff>(found->second.first));
        return static_cast<bool>(file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())));
    }
    return !impl_->folder.empty() && ReadFileBytes(impl_->folder / file_name, bytes);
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
    std::vector<std::uint8_t> bytes;
    if (!ReadFile(name + ".pmodel", bytes)) {
        error = "no cooked model \"" + name + "\"";
        return nullptr;
    }
    // Both headers have the same length.
    const std::string header = kModelFileHeader;
    const std::string header_version2 = kModelFileHeaderVersion2;
    int version = 0;
    if (bytes.size() >= header.size() && std::memcmp(bytes.data(), header.data(), header.size()) == 0) {
        version = 3;
    } else if (bytes.size() >= header_version2.size() &&
               std::memcmp(bytes.data(), header_version2.data(), header_version2.size()) == 0) {
        version = 2;
    } else {
        error = name + ": not a poligon model file";
        return nullptr;
    }
    auto loaded = std::make_unique<LoadedModel>();
    Reader reader(bytes.data() + header.size(), bytes.size() - header.size());
    std::vector<std::uint8_t> animation_archive;
    if (!ReadModelData(reader, loaded->model, version) || !reader.Array(animation_archive)) {
        error = name + ": the model file is broken";
        return nullptr;
    }
    if (!animation_archive.empty()) {
        std::string animation_error;
        loaded->animations = AnimationSet::LoadArchive(loaded->model.skeleton, animation_archive, animation_error);
        if (loaded->animations == nullptr) {
            error = name + ": " + animation_error;
            return nullptr;
        }
    }
    const size_t slots = version >= 3 ? kModelImageSlots : 4;
    std::vector<CompressedImage> images(loaded->model.materials.size() * slots);
    std::vector<bool> present(images.size(), false);
    for (size_t i = 0; i < images.size(); ++i) {
        std::uint8_t has = 0;
        if (!reader.Raw(has) || (has != 0 && !ReadImage(reader, images[i]))) {
            error = name + ": the model file is broken";
            return nullptr;
        }
        present[i] = has != 0;
    }
    std::uint32_t lod_count = 0;
    if (!reader.Raw(lod_count) || lod_count > 8) {
        error = name + ": the model file is broken";
        return nullptr;
    }
    loaded->lod_models.resize(lod_count);
    for (Model& lod : loaded->lod_models) {
        if (!ReadModelData(reader, lod, version)) {
            error = name + ": the model file is broken";
            return nullptr;
        }
    }
    std::uint8_t has_impostor = 0;
    Impostor impostor_shape;
    CompressedImage impostor_color;
    CompressedImage impostor_normal;
    if (!reader.Raw(has_impostor) ||
        (has_impostor != 0 && (!reader.Raw(impostor_shape.frames_per_side) || !reader.Raw(impostor_shape.center) ||
                               !reader.Raw(impostor_shape.radius) || !ReadImage(reader, impostor_color) ||
                               !ReadImage(reader, impostor_normal)))) {
        error = name + ": the model file is broken";
        return nullptr;
    }

    // To the graphics card: meshes and materials as UploadModel makes them, then the
    // compressed textures.
    loaded->render = UploadModel(renderer, loaded->model);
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
    for (Model& lod : loaded->lod_models) {
        // A skinned simpler level was exported with its own copy of the skeleton, whose joints
        // may be in another order: point its weights at the full model's joints by name, so
        // that every level is posed by the same joint matrices.
        std::vector<std::uint8_t> to_full(lod.skeleton.joints.size(), 0);
        for (size_t j = 0; j < lod.skeleton.joints.size(); ++j) {
            const int full = loaded->model.skeleton.FindJoint(lod.skeleton.joints[j].name.c_str());
            if (full < 0) {
                error = name + ": a simpler level has joint \"" + lod.skeleton.joints[j].name + "\", which the full model lacks";
                return nullptr;
            }
            to_full[j] = static_cast<std::uint8_t>(full);
        }
        std::vector<MeshHandle> meshes;
        for (ModelMesh& mesh : lod.meshes) {
            const int vertex_count = static_cast<int>(mesh.vertices.size());
            const int index_count = static_cast<int>(mesh.indices.size());
            if (mesh.skin.empty()) {
                meshes.push_back(renderer.CreateMesh(mesh.vertices.data(), vertex_count, mesh.indices.data(), index_count));
                continue;
            }
            for (SkinVertex& skin : mesh.skin) {
                for (std::uint8_t& joint : skin.joints) {
                    if (joint >= to_full.size()) {
                        error = name + ": the model file is broken";
                        return nullptr;
                    }
                    joint = to_full[joint];
                }
            }
            meshes.push_back(renderer.CreateSkinnedMesh(mesh.vertices.data(), mesh.skin.data(), vertex_count, mesh.indices.data(),
                                                        index_count));
        }
        loaded->lod_meshes.push_back(std::move(meshes));
    }
    if (has_impostor != 0) {
        // Version 2 files hold impostors baked before occlusion went into the normal's alpha.
        loaded->impostor = renderer.CreateImpostor(impostor_color, impostor_normal, impostor_shape.frames_per_side,
                                                   impostor_shape.center, impostor_shape.radius, version >= 3);
    }
    const LoadedModel* result = loaded.get();
    impl_->models[name] = std::move(loaded);
    return result;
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
