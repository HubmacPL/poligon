// The asset list, cooking sources into cooked files, and packing them into an archive
// (poligon/assets/cooking.h).
#include "poligon/assets/cooking.h"

#include <cmath>
#include <cstring>

#include "poligon/animation/animation_build.h"
#include "poligon/assets/model_import.h"
#include "poligon/render/impostor.h"
#include "poligon/render/shader_package.h"
#include "../asset_format.h"

namespace poligon {

using namespace asset_format;

namespace {

// A sound's cooked file keeps its source's kind: .wav or .ogg (lower case).
std::string SoundExtension(const std::string& source) {
    std::string extension = fs::path(source).extension().string();
    for (char& c : extension) {
        c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    }
    return extension;
}

std::string CookedFileName(const AssetEntry& entry) {
    switch (entry.kind) {
    case AssetKind::Texture:
        return entry.name + ".ptex";
    case AssetKind::Model:
        return entry.name + ".pmodel";
    case AssetKind::Shader:
        return entry.name + ".pshader";
    case AssetKind::Sound:
        return entry.name + SoundExtension(entry.source);
    }
    return entry.name;
}

// A shader asset's source: absolute, or relative to the source folder (a game's build folder
// is rarely inside its asset sources).
fs::path ShaderSourcePath(const AssetEntry& entry, const fs::path& source_folder) {
    const fs::path source(entry.source);
    return source.is_absolute() ? source : source_folder / source;
}

bool IsValidChannels(const std::string& channels) {
    if (channels.empty() || channels.size() > 4) {
        return false;
    }
    for (const char c : channels) {
        if (std::string("rgba01").find(c) == std::string::npos) {
            return false;
        }
    }
    return true;
}

// The image with its channels picked (MaterialTextureSetting::channels).
Image PickChannels(const Image& image, const std::string& channels) {
    if (channels.empty()) {
        return image;
    }
    Image picked = image;
    for (size_t pixel = 0; pixel < static_cast<size_t>(image.width) * static_cast<size_t>(image.height); ++pixel) {
        const std::uint8_t* source = &image.pixels[pixel * 4];
        std::uint8_t* target = &picked.pixels[pixel * 4];
        for (int channel = 0; channel < 4; ++channel) {
            const char pick = channel < static_cast<int>(channels.size()) ? channels[static_cast<size_t>(channel)] : (channel == 3 ? '1' : '0');
            target[channel] = pick == 'r' ? source[0] : pick == 'g' ? source[1] : pick == 'b' ? source[2] : pick == 'a' ? source[3]
                              : pick == '1' ? std::uint8_t{255} : std::uint8_t{0};
        }
    }
    return picked;
}

bool IsValidName(const std::string& name) {
    if (name.empty() || name.front() == '/' || name.find("..") != std::string::npos) {
        return false;
    }
    return std::all_of(name.begin(), name.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '/' ||
               c == '.';
    });
}

// The texture format a model's image gets: cut-out colors keep their alpha.
CompressedImage CompressModelImage(const Image& image, TextureFormat format, bool is_color, float coverage_cutoff,
                                   int max_size) {
    TextureCompressionOptions options;
    options.format = (image.width % 4 == 0 && image.height % 4 == 0) ? format : TextureFormat::Rgba8;
    options.is_color = is_color;
    options.coverage_cutoff = coverage_cutoff;
    options.max_size = max_size;
    return CompressImage(image, options);
}

// Two 64-bit hashes of the same bytes, made differently (FNV-1a byte by byte; MurmurHash3's
// finalizer over 8-byte words), so that two different images give the same name only if
// both collide.
struct TwoHashes {
    std::uint64_t first = 0xCBF29CE484222325ull;
    std::uint64_t second = 0x9E3779B97F4A7C15ull;

    static std::uint64_t Mix(std::uint64_t x) {
        x ^= x >> 33;
        x *= 0xFF51AFD7ED558CCDull;
        x ^= x >> 33;
        x *= 0xC4CEB9FE1A85EC53ull;
        x ^= x >> 33;
        return x;
    }
    void Add(const void* data, size_t size) {
        const auto* bytes = static_cast<const std::uint8_t*>(data);
        for (size_t i = 0; i < size; ++i) {
            first = (first ^ bytes[i]) * 0x100000001B3ull;
        }
        size_t i = 0;
        for (; i + 8 <= size; i += 8) {
            std::uint64_t word = 0;
            std::memcpy(&word, bytes + i, 8);
            second = Mix(second ^ word);
        }
        for (; i < size; ++i) {
            second = Mix(second ^ bytes[i]);
        }
        second = Mix(second ^ static_cast<std::uint64_t>(size));
    }
    template <typename T>
    void AddValue(const T& value) {
        Add(&value, sizeof(T));
    }
};

// The name a model's image is cooked under (see kSharedTextureFolder): the same image cooked
// with the same settings by the same cooker gets the same name, whichever model it is in.
std::string SharedTextureName(const Image& image, const TextureCompressionOptions& options) {
    TwoHashes hashes;
    hashes.AddValue(static_cast<std::int32_t>(kCookVersion));
    hashes.AddValue(static_cast<std::int32_t>(options.format));
    hashes.AddValue(static_cast<std::int32_t>(options.is_color ? 1 : 0));
    hashes.AddValue(static_cast<std::int32_t>(options.generate_mipmaps ? 1 : 0));
    hashes.AddValue(options.coverage_cutoff);
    hashes.AddValue(static_cast<std::int32_t>(options.max_size));
    hashes.AddValue(static_cast<std::int32_t>(image.width));
    hashes.AddValue(static_cast<std::int32_t>(image.height));
    hashes.Add(image.pixels.data(), image.pixels.size());
    char name[33];
    std::snprintf(name, sizeof(name), "%016llx%016llx", static_cast<unsigned long long>(hashes.first),
                  static_cast<unsigned long long>(hashes.second));
    return std::string(kSharedTextureFolder) + name;
}

// The shared textures of one CookAssets run.
struct TextureCooking {
    fs::path cooked_folder;
    // Written or found on disk in this run: not looked at again.
    std::set<std::string> present;
    int cooked = 0;
    int reused = 0;
};

// Cooks one image of a model into its shared texture unless that is cooked already; returns
// the texture's name.
std::string CookSharedTexture(const Image& image, const TextureCompressionOptions& options, TextureCooking& textures,
                              std::string& error) {
    const std::string name = SharedTextureName(image, options);
    if (textures.present.count(name) > 0) {
        ++textures.reused;
        return name;
    }
    const fs::path path = textures.cooked_folder / (name + ".ptex");
    std::error_code ec;
    if (fs::exists(path, ec)) {
        ++textures.reused;
    } else {
        // Written under another name first, so that a cook stopped halfway leaves no broken
        // file that a later run would take as cooked.
        const fs::path part = textures.cooked_folder / (name + ".ptex.part");
        fs::create_directories(path.parent_path(), ec);
        if (!SaveCompressedImage(part.string().c_str(), CompressImage(image, options))) {
            error = "cannot write " + part.string();
            return "";
        }
        fs::rename(part, path, ec);
        if (ec) {
            error = "cannot write " + path.string();
            return "";
        }
        ++textures.cooked;
    }
    textures.present.insert(name);
    return name;
}

// The head of a cooked model file (version 6), read from the start of the file only. False
// when the file is missing, of an older version or broken.
bool ReadCookedModelHead(const fs::path& path, ModelFileHead& head) {
    std::vector<std::uint8_t> bytes(4096);
    {
        std::ifstream file(path, std::ios::binary);
        file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        bytes.resize(static_cast<size_t>(file.gcount()));
    }
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (GetModelFileVersion(bytes.data(), bytes.size()) < 6) {
            return false;
        }
        Reader reader(bytes.data() + GetModelFileHeaderLength(), bytes.size() - GetModelFileHeaderLength());
        if (ReadModelFileHead(reader, head)) {
            return true;
        }
        // A head longer than the first bytes: read the whole file.
        if (attempt == 0 && !ReadFileBytes(path, bytes)) {
            return false;
        }
    }
    return false;
}

// Where the cooker notes an image file: relative to the source folder when it lies inside it.
std::string SourceRelativePath(const fs::path& file, const fs::path& source_folder) {
    std::error_code ec;
    const fs::path relative = fs::relative(file, source_folder, ec);
    if (ec || relative.empty() || *relative.begin() == "..") {
        return fs::absolute(file, ec).generic_string();
    }
    return relative.generic_string();
}

bool LoadListShader(const AssetList& list, const std::string& name, const fs::path& source_folder, ShaderPackage& package,
                    std::string& error) {
    const AssetEntry* entry = list.Find(name);
    if (entry == nullptr || entry->kind != AssetKind::Shader) {
        error = "\"" + name + "\" is not a shader of the list";
        return false;
    }
    if (!LoadShaderPackage(ShaderSourcePath(*entry, source_folder).string().c_str(), package, error)) {
        return false;
    }
    if (package.kind != ShaderPackageKind::Material) {
        error = "\"" + name + "\" is not a material shader";
        return false;
    }
    return true;
}

// The 32-bit words of a parameter's values as written in the list, by the parameter's type.
bool ParameterWords(const ShaderParameter& parameter, const std::vector<std::string>& values, std::vector<std::uint32_t>& words) {
    words.clear();
    for (const std::string& value : values) {
        char* end = nullptr;
        std::uint32_t word = 0;
        if (parameter.type == ShaderValueType::Float) {
            const float number = std::strtof(value.c_str(), &end);
            std::memcpy(&word, &number, 4);
        } else if (parameter.type == ShaderValueType::Int) {
            const std::int32_t number = static_cast<std::int32_t>(std::strtol(value.c_str(), &end, 10));
            std::memcpy(&word, &number, 4);
        } else {
            word = static_cast<std::uint32_t>(std::strtoul(value.c_str(), &end, 10));
        }
        if (end == value.c_str() || *end != '\0') {
            return false;
        }
        words.push_back(word);
    }
    return true;
}

// A material block of the list (MaterialSettings) on one material of a model: the shader's
// name, its parameters checked against the shader's reflection, its textures cooked like the
// material's own images and named in the model file's head.
bool ApplyMaterialSettings(const AssetEntry& entry, const MaterialSettings& settings, const ShaderPackage& package,
                           const fs::path& source_folder, ModelMaterial& material, TextureCooking& textures, ModelFileHead& head,
                           std::string& error) {
    const auto fail = [&](int line, const std::string& message) {
        error = "line " + std::to_string(line) + ": " + message;
        return false;
    };
    material.shader = settings.shader;
    material.shader_parameters.clear();
    material.shader_textures.clear();
    MaterialShaderHandle handle;
    handle.id = 1;
    handle.package = &package;
    Material probe;
    probe.SetShader(handle);
    for (const MaterialParameterSetting& setting : settings.parameters) {
        const ShaderParameter* parameter = package.FindParameter(setting.name);
        if (parameter == nullptr) {
            return fail(setting.line, "material shader \"" + package.name + "\" has no parameter \"" + setting.name + "\"");
        }
        std::vector<std::uint32_t> words;
        if (!ParameterWords(*parameter, setting.values, words)) {
            return fail(setting.line, "\"" + setting.name + "\" is " + ShaderValueTypeName(*parameter) + "; a value is not a number of that type");
        }
        std::string message;
        if (!probe.SetParameterWords(setting.name.c_str(), words.data(), static_cast<int>(words.size()), &message)) {
            return fail(setting.line, message);
        }
        material.shader_parameters.push_back({setting.name, words});
    }
    const char* const slot_names[kModelImageSlots] = {"base_color", "normal", "orm", "emissive", "occlusion"};
    const Image* slot_images[kModelImageSlots] = {&material.base_color_texture, &material.normal_texture, &material.orm_texture,
                                                  &material.emissive_texture, &material.occlusion_texture};
    const auto slot_of = [&](const std::string& name) {
        for (int slot = 0; slot < kModelImageSlots; ++slot) {
            if (name == slot_names[slot]) {
                return slot;
            }
        }
        return -1;
    };
    const auto cook = [&](const std::string& name, const Image& image, const std::string& from, const std::string& channels,
                          bool has_format, TextureFormat format, bool has_color, bool is_color) {
        const Image picked = PickChannels(image, channels);
        TextureCompressionOptions options;
        if (has_format) {
            options.format = format;
        } else if (channels.size() == 1) {
            options.format = TextureFormat::Bc4;
        } else if (channels.size() == 2 || from == "normal") {
            options.format = TextureFormat::Bc5;
        } else if (channels.size() == 4 ||
                   (from == "base_color" && (material.alpha_cutoff > 0.0f || material.blend))) {
            options.format = TextureFormat::Bc3;
        } else if (from == "occlusion") {
            options.format = TextureFormat::Bc4;
        } else {
            options.format = TextureFormat::Bc1;
        }
        if (picked.width % 4 != 0 || picked.height % 4 != 0) {
            options.format = TextureFormat::Rgba8;
        }
        options.is_color = has_color ? is_color : (from == "base_color" || from == "emissive");
        options.coverage_cutoff = from == "base_color" && channels.empty() ? material.alpha_cutoff : 0.0f;
        options.max_size = entry.texture_max_size;
        const std::string texture = CookSharedTexture(picked, options, textures, error);
        if (texture.empty()) {
            return false;
        }
        const auto found = std::find(head.textures.begin(), head.textures.end(), texture);
        material.shader_textures.push_back({name, static_cast<std::int32_t>(found - head.textures.begin())});
        if (found == head.textures.end()) {
            head.textures.push_back(texture);
        }
        return true;
    };
    std::set<std::string> set_by_list;
    for (const MaterialTextureSetting& setting : settings.textures) {
        if (package.FindTexture(setting.name) == nullptr) {
            return fail(setting.line, "material shader \"" + package.name + "\" has no texture \"" + setting.name + "\"");
        }
        Image image;
        if (!setting.from.empty()) {
            const Image& own = *slot_images[slot_of(setting.from)];
            if (own.width == 0) {
                return fail(setting.line, "material \"" + material.name + "\" has no " + setting.from + " image in the model file");
            }
            image = own;
        } else {
            if (!LoadImageFromFile((source_folder / setting.file).string().c_str(), image, error)) {
                return fail(setting.line, error);
            }
            head.image_sources.push_back(setting.file);
        }
        if (!cook(setting.name, image, setting.from, setting.channels, setting.has_format, setting.format, setting.has_color,
                  setting.is_color)) {
            return fail(setting.line, error);
        }
        set_by_list.insert(setting.name);
    }
    // The shader's textures named like the material's own images get those images.
    for (const ShaderTexture& texture : package.textures) {
        const int slot = slot_of(texture.name);
        if (slot < 0 || set_by_list.count(texture.name) != 0 || slot_images[slot]->width == 0) {
            continue;
        }
        if (!cook(texture.name, *slot_images[slot], texture.name, std::string(), false, TextureFormat::Bc1, false, false)) {
            return fail(settings.line, error);
        }
    }
    return true;
}

// An impostor at the end of a model file: its two images compressed with their alpha (BC3), and
// the third when it has one.
void WriteImpostor(Writer& writer, const Impostor& impostor) {
    writer.Raw(static_cast<std::uint8_t>(1));
    writer.Raw(static_cast<std::int32_t>(impostor.frames_per_side));
    writer.Raw(impostor.center);
    writer.Raw(impostor.radius);
    WriteImage(writer, CompressModelImage(impostor.color, TextureFormat::Bc3, true, 0.5f, 0));
    WriteImage(writer, CompressModelImage(impostor.normal, TextureFormat::Bc3, false, 0.0f, 0));
    writer.Raw(static_cast<std::uint8_t>(impostor.custom.width != 0 ? 1 : 0));
    if (impostor.custom.width != 0) {
        WriteImage(writer, CompressModelImage(impostor.custom, TextureFormat::Bc3, false, 0.0f, 0));
    }
}

// Bakes the impostors of models cooked now with "impostor bake": each model as AssetLibrary
// loads it from the cooked folder, on one headless renderer; the model file, written without an
// impostor, gets it in place of its last byte. A model that fails is deleted, so the next cook
// makes it again. The library is closed before returning: the renderer may be the caller's.
void BakeCookedImpostors(const std::vector<const AssetEntry*>& entries, const char* cooked_folder, Renderer& renderer,
                         CookReport& report) {
    AssetLibrary library;
    std::string error;
    if (!library.Open(cooked_folder, error)) {
        report.errors.push_back("baking impostors: " + error);
        return;
    }
    for (const AssetEntry* entry : entries) {
        const fs::path path = fs::path(cooked_folder) / CookedFileName(*entry);
        const auto fail = [&](const std::string& message) {
            report.errors.push_back(entry->name + ": baking its impostor: " + message);
            std::error_code ignored;
            fs::remove(path, ignored);
        };
        const LoadedModel* loaded = library.LoadModel(renderer, entry->name, error);
        if (loaded == nullptr) {
            fail(error);
            continue;
        }
        Impostor impostor;
        const bool baked = BakeModelImpostor(renderer, loaded->model, loaded->render, entry->impostor_frames, entry->impostor_size,
                                             entry->impostor_keep_origin, impostor, error);
        library.UnloadModel(renderer, entry->name);
        if (!baked) {
            fail(error);
            continue;
        }
        std::vector<std::uint8_t> bytes;
        if (!ReadFileBytes(path, bytes) || bytes.empty() || bytes.back() != 0) {
            fail("cannot read back " + path.string());
            continue;
        }
        Writer writer;
        writer.data.assign(bytes.begin(), bytes.end() - 1);
        WriteImpostor(writer, impostor);
        std::ofstream file(path, std::ios::binary);
        file.write(reinterpret_cast<const char*>(writer.data.data()), static_cast<std::streamsize>(writer.data.size()));
        if (!file) {
            file.close();
            fail("cannot write " + path.string());
            continue;
        }
        ++report.impostors_baked;
    }
}

bool CookModel(const AssetList& list, const AssetEntry& entry, const fs::path& source_folder, const fs::path& output,
               std::vector<std::string>& blended, TextureCooking& textures, std::string& error) {
    // Simpler levels first: their joints go into the full model's skeleton too, so that a
    // level may follow a joint the full model's mesh does not (all levels are posed by the
    // full model's joint matrices; AssetLibrary matches their joints by name).
    std::vector<Model> simpler_levels(entry.lods.size());
    ModelImportOptions import_options;
    for (size_t i = 0; i < entry.lods.size(); ++i) {
        if (!LoadModelFromFile((source_folder / entry.lods[i]).string().c_str(), simpler_levels[i], error, false)) {
            error = entry.lods[i] + ": " + error;
            return false;
        }
        for (const Joint& joint : simpler_levels[i].skeleton.joints) {
            import_options.extra_joints.push_back(joint.name);
        }
    }
    import_options.extra_joints.insert(import_options.extra_joints.end(), entry.keep_joints.begin(), entry.keep_joints.end());
    import_options.keep_all_joints = entry.keep_all_joints;
    Model model;
    if (!LoadModelFromFile((source_folder / entry.source).string().c_str(), model, error, import_options)) {
        return false;
    }
    for (const std::string& name : entry.keep_joints) {
        if (model.skeleton.FindJoint(name.c_str()) < 0) {
            error = "keep_joint " + name + ": " + entry.source + (model.skeleton.joints.empty() ? " has no skeleton" : " has no node of that name");
            return false;
        }
    }
    if (!model.skeleton.joints.empty()) {
        // A joint only simpler levels follow has its bind pose from the level that follows it
        // (the full model's file may not keep it: Assimp drops bones without weights).
        const auto followed = [](const Model& level) {
            std::vector<bool> joints(level.skeleton.joints.size(), false);
            for (const ModelMesh& mesh : level.meshes) {
                for (const SkinVertex& skin : mesh.skin) {
                    for (int slot = 0; slot < 4; ++slot) {
                        if (skin.weights[slot] > 0.0f && skin.joints[slot] < joints.size()) {
                            joints[skin.joints[slot]] = true;
                        }
                    }
                }
            }
            return joints;
        };
        std::vector<bool> full_followed = followed(model);
        for (size_t i = 0; i < simpler_levels.size(); ++i) {
            const Model& level = simpler_levels[i];
            const std::vector<bool> level_followed = followed(level);
            for (size_t j = 0; j < level.skeleton.joints.size(); ++j) {
                const Joint& joint = level.skeleton.joints[j];
                const int full = model.skeleton.FindJoint(joint.name.c_str());
                if (full < 0) {
                    error = entry.lods[i] + ": joint \"" + joint.name + "\" is not a node of " + entry.source;
                    return false;
                }
                if (level_followed[j] && !full_followed[static_cast<size_t>(full)]) {
                    model.skeleton.joints[static_cast<size_t>(full)].inverse_bind = joint.inverse_bind;
                    full_followed[static_cast<size_t>(full)] = true;
                }
            }
        }
    }
    for (ModelMaterial& material : model.materials) {
        material.occlusion_direct = entry.occlusion_direct;
    }
    for (const std::string& name : entry.blend_as_cutout) {
        bool found = false;
        for (ModelMaterial& material : model.materials) {
            if (name != "*" && material.name != name) {
                continue;
            }
            found = true;
            if (material.blend) {
                material.blend = false;
                material.alpha_cutoff = 0.5f;
            }
        }
        if (!found && name != "*") {
            error = "blend_as_cutout: the model has no material \"" + name + "\"";
            return false;
        }
    }
    for (const ModelMaterial& material : model.materials) {
        if (material.blend) {
            blended.push_back(entry.name + ": " + material.name);
        }
    }
    // Each material's five images, compressed into shared textures: color (BC1, or BC3 for
    // cut-outs and blended materials, which are the ones that read its alpha), normal map
    // (BC5: x and y), occlusion-roughness-metallic (BC1), emission (BC1, a color), occlusion
    // (BC4: one channel). The model file keeps each slot's index in the head's list (-1: none).
    ModelFileHead head;
    for (const std::string& file : model.image_files) {
        head.image_sources.push_back(SourceRelativePath(file, source_folder));
    }
    std::vector<std::int32_t> slots;
    for (const ModelMaterial& material : model.materials) {
        const Image* images[kModelImageSlots] = {&material.base_color_texture, &material.normal_texture, &material.orm_texture,
                                                 &material.emissive_texture, &material.occlusion_texture};
        for (int slot = 0; slot < kModelImageSlots; ++slot) {
            const Image& image = *images[slot];
            if (image.width == 0) {
                slots.push_back(-1);
                continue;
            }
            const TextureFormat format = slot == 0 ? (material.alpha_cutoff > 0.0f || material.blend ? TextureFormat::Bc3 : TextureFormat::Bc1)
                                         : slot == 1 ? TextureFormat::Bc5
                                         : slot == 4 ? TextureFormat::Bc4
                                                     : TextureFormat::Bc1;
            TextureCompressionOptions options;
            options.format = (image.width % 4 == 0 && image.height % 4 == 0) ? format : TextureFormat::Rgba8;
            options.is_color = slot == 0 || slot == 3;
            options.coverage_cutoff = slot == 0 ? material.alpha_cutoff : 0.0f;
            options.max_size = entry.texture_max_size;
            const std::string name = CookSharedTexture(image, options, textures, error);
            if (name.empty()) {
                return false;
            }
            const auto found = std::find(head.textures.begin(), head.textures.end(), name);
            slots.push_back(static_cast<std::int32_t>(found - head.textures.begin()));
            if (found == head.textures.end()) {
                head.textures.push_back(name);
            }
        }
    }
    // Material shaders (the list's material blocks, docs/en/shaders.md). Meshes keep the extra
    // vertex stream only when their material's shader reads it.
    std::set<std::string> reads_extra;
    for (const MaterialSettings& settings : entry.materials) {
        ShaderPackage package;
        if (!LoadListShader(list, settings.shader, source_folder, package, error)) {
            error = "line " + std::to_string(settings.line) + ": " + error;
            return false;
        }
        bool matched = false;
        for (ModelMaterial& material : model.materials) {
            if (settings.material != "*" && material.name != settings.material) {
                continue;
            }
            matched = true;
            if (!ApplyMaterialSettings(entry, settings, package, source_folder, material, textures, head, error)) {
                return false;
            }
            if ((package.flags & kShaderVertexExtra) != 0) {
                reads_extra.insert(material.name);
            }
        }
        if (!matched) {
            error = "line " + std::to_string(settings.line) + ": the model has no material \"" + settings.material + "\"";
            return false;
        }
    }
    for (ModelMesh& mesh : model.meshes) {
        if (reads_extra.count(model.materials[static_cast<size_t>(mesh.material_index)].name) == 0) {
            mesh.extra.clear();
        }
    }
    Writer writer;
    const std::string header = kModelFileHeader;
    writer.data.insert(writer.data.end(), header.begin(), header.end());
    WriteModelFileHead(writer, head);
    WriteModelData(writer, model);
    // The skeleton and clips, built by ozz-animation and stored as its archive, so that
    // loading needs no building (empty when the model has no clips).
    std::vector<std::uint8_t> animation_archive;
    if (!model.animations.empty() && !model.skeleton.joints.empty()) {
        RootMotionSettings root_motion;
        root_motion.joint = entry.root_motion_joint;
        root_motion.vertical = entry.root_motion_vertical;
        root_motion.turn = entry.root_motion_turn;
        if (!root_motion.joint.empty() && model.skeleton.FindJoint(root_motion.joint.c_str()) < 0) {
            error = "no joint \"" + root_motion.joint + "\" for root_motion";
            return false;
        }
        animation_archive =
            BuildAnimationSet(model.skeleton, model.animations, root_motion.joint.empty() ? nullptr : &root_motion)->SaveArchive();
    }
    writer.Array(animation_archive);
    writer.Array(slots);
    // Simpler levels: mesh data only.
    writer.Raw(static_cast<std::uint32_t>(entry.lods.size()));
    for (Model& simpler : simpler_levels) {
        for (ModelMesh& mesh : simpler.meshes) {
            if (reads_extra.count(simpler.materials[static_cast<size_t>(mesh.material_index)].name) == 0) {
                mesh.extra.clear();
            }
        }
        WriteModelData(writer, simpler);
    }
    // The impostor from its file; none yet when the cooker bakes it (BakeCookedImpostors).
    if (!entry.impostor.empty()) {
        Impostor impostor;
        if (!LoadImpostor((source_folder / entry.impostor).string().c_str(), impostor, error)) {
            return false;
        }
        WriteImpostor(writer, impostor);
    } else {
        writer.Raw(static_cast<std::uint8_t>(0));
    }
    std::error_code ignored;
    fs::create_directories(output.parent_path(), ignored);
    std::ofstream file(output, std::ios::binary);
    file.write(reinterpret_cast<const char*>(writer.data.data()), static_cast<std::streamsize>(writer.data.size()));
    if (!file) {
        error = "cannot write " + output.string();
        return false;
    }
    return true;
}

// A sound is copied as it is, once its first bytes say it is what its name says.
bool CookSound(const AssetEntry& entry, const fs::path& source_folder, const fs::path& output, std::string& error) {
    std::vector<std::uint8_t> bytes;
    const fs::path source = source_folder / entry.source;
    if (!ReadFileBytes(source, bytes)) {
        error = "cannot read " + source.string();
        return false;
    }
    const std::string extension = SoundExtension(entry.source);
    if (extension != ".wav" && extension != ".ogg") {
        error = source.string() + ": a sound must be a .wav or .ogg file";
        return false;
    }
    const bool wave = bytes.size() >= 12 && std::memcmp(bytes.data(), "RIFF", 4) == 0 && std::memcmp(bytes.data() + 8, "WAVE", 4) == 0;
    const bool ogg = bytes.size() >= 4 && std::memcmp(bytes.data(), "OggS", 4) == 0;
    if ((extension == ".wav" && !wave) || (extension == ".ogg" && !ogg)) {
        error = source.string() + ": not a " + extension.substr(1) + " file";
        return false;
    }
    std::error_code ignored;
    fs::create_directories(output.parent_path(), ignored);
    std::ofstream file(output, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!file) {
        error = "cannot write " + output.string();
        return false;
    }
    return true;
}

bool CookShader(const AssetEntry& entry, const fs::path& source_folder, const fs::path& output, std::string& error) {
    std::vector<std::uint8_t> bytes;
    const fs::path source = ShaderSourcePath(entry, source_folder);
    if (!ReadFileBytes(source, bytes)) {
        error = "cannot read " + source.string();
        return false;
    }
    ShaderPackage package;
    if (!ParseShaderPackage(bytes.data(), bytes.size(), package, error)) {
        error = source.string() + ": " + error;
        return false;
    }
    std::error_code ignored;
    fs::create_directories(output.parent_path(), ignored);
    std::ofstream file(output, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!file) {
        error = "cannot write " + output.string();
        return false;
    }
    return true;
}

bool CookTexture(const AssetEntry& entry, const fs::path& source_folder, const fs::path& output, std::string& error) {
    Image loaded;
    if (!LoadImageFromFile((source_folder / entry.source).string().c_str(), loaded, error)) {
        return false;
    }
    const Image image = PickChannels(loaded, entry.channels);
    TextureCompressionOptions options;
    options.format = entry.format;
    options.is_color = entry.is_color;
    options.coverage_cutoff = entry.coverage_cutoff;
    options.max_size = entry.max_size;
    Image sized = image;
    while (options.max_size > 0 && (sized.width > options.max_size || sized.height > options.max_size)) {
        sized = MakeHalfSizeImage(sized, options.is_color);
    }
    if (options.format != TextureFormat::Rgba8 && (sized.width % 4 != 0 || sized.height % 4 != 0)) {
        error = "block compression needs a size that is a multiple of 4";
        return false;
    }
    std::error_code ignored;
    fs::create_directories(output.parent_path(), ignored);
    if (!SaveCompressedImage(output.string().c_str(), CompressImage(sized, options))) {
        error = "cannot write " + output.string();
        return false;
    }
    return true;
}

} // namespace

const AssetEntry* AssetList::Find(const std::string& name) const {
    for (const AssetEntry& entry : entries) {
        if (entry.name == name) {
            return &entry;
        }
    }
    return nullptr;
}

namespace {

// What a "plant_..." line may hold; empty when it is right. The values' meaning is the world's
// (ParsePlantSettings, poligon/world/plants.h); here only words and numbers are checked, so that
// a mistake is found when cooking.
std::string CheckPlantLine(const std::string& key, const std::vector<std::string>& values) {
    const auto is_number = [](const std::string& text) {
        char* end = nullptr;
        const float value = std::strtof(text.c_str(), &end);
        return !text.empty() && *end == '\0' && std::isfinite(value);
    };
    if (key == "plant_collider") {
        return values.size() == 1 && (values[0] == "none" || values[0] == "trunk" || values[0] == "block")
                   ? ""
                   : "\"plant_collider\" takes none, trunk or block";
    }
    if (key == "plant_split" || key == "plant_keep_origin" || key == "plant_casts_ambient_occlusion") {
        return values.size() == 1 && (values[0] == "0" || values[0] == "1") ? "" : "\"" + key + "\" takes 0 or 1";
    }
    size_t first_number = 0;
    size_t least = 1;
    size_t most = 1;
    if (key == "plant_distances") {
        most = 8;
    } else if (key == "plant_wind") {
        least = most = 2;
    } else if (key == "plant_parameter") {
        first_number = 1;
        least = 2;
        most = 17;
    } else if (key != "plant_distance_without_impostor" && key != "plant_shadow_distance" && key != "plant_shadow_bias" &&
               key != "plant_normal_up" && key != "plant_occlusion_direct" && key != "plant_trunk_radius") {
        return "unknown setting \"" + key + "\" of a plant";
    }
    bool good = values.size() >= least && values.size() <= most;
    for (size_t i = first_number; good && i < values.size(); ++i) {
        good = is_number(values[i]);
        if (good && key == "plant_distances") {
            good = std::strtof(values[i].c_str(), nullptr) > (i > 0 ? std::strtof(values[i - 1].c_str(), nullptr) : 0.0f);
        }
    }
    return good ? "" : "\"" + key + "\" has a wrong number of values, or one that is not a number (distances must grow)";
}

// NAME.pplant beside the model file: written when it changed, removed when the list has no
// plant lines for the model any more. It is made on every cook, whatever its model's age.
bool WritePlantFile(const AssetEntry& entry, const char* cooked_folder) {
    const fs::path path = fs::path(cooked_folder) / (entry.name + ".pplant");
    std::error_code ec;
    if (entry.plant_lines.empty()) {
        fs::remove(path, ec);
        return true;
    }
    std::string text = "poligon-plant 1\n";
    for (const std::string& line : entry.plant_lines) {
        text += line + "\n";
    }
    std::string existing;
    if (fs::exists(path, ec) && ReadFileText(path, existing) && existing == text) {
        return true;
    }
    fs::create_directories(path.parent_path(), ec);
    std::ofstream file(path, std::ios::binary);
    file << text;
    return static_cast<bool>(file);
}

} // namespace

bool ParseAssetList(const std::string& text, AssetList& list, std::string& error) {
    AssetList parsed;
    std::istringstream stream(text);
    std::string line;
    int line_number = 0;
    std::set<std::string> names;
    const auto fail = [&](const std::string& message) {
        error = "line " + std::to_string(line_number) + ": " + message;
        return false;
    };
    bool header_seen = false;
    while (std::getline(stream, line)) {
        ++line_number;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        std::istringstream words(line);
        std::string key;
        if (!(words >> key) || key[0] == '#') {
            continue;
        }
        if (!header_seen) {
            int version = 0;
            if (key != "poligon-assets" || !(words >> version) || version != 1) {
                return fail("the file must start with \"poligon-assets 1\"");
            }
            header_seen = true;
            continue;
        }
        std::string value;
        words >> value;
        std::string extra;
        if (key == "blend_as_cutout") {
            // Takes the rest of the line: material names may hold spaces.
            if (parsed.entries.empty() || parsed.entries.back().kind != AssetKind::Model) {
                return fail("\"blend_as_cutout\" is a setting of a model");
            }
            std::string name = value;
            while (words >> extra) {
                name += " " + extra;
            }
            if (name.empty()) {
                return fail("\"blend_as_cutout\" needs a material name, or * for all");
            }
            parsed.entries.back().blend_as_cutout.push_back(name);
            continue;
        }
        if (key == "root_motion") {
            // Takes the rest of the line: joint names may hold spaces.
            if (parsed.entries.empty() || parsed.entries.back().kind != AssetKind::Model) {
                return fail("\"root_motion\" is a setting of a model");
            }
            std::string name = value;
            while (words >> extra) {
                name += " " + extra;
            }
            if (name.empty()) {
                return fail("\"root_motion\" needs the name of the joint that moves with the character");
            }
            parsed.entries.back().root_motion_joint = name;
            continue;
        }
        // How a model is used as a plant: kept as written for NAME.pplant.
        if (key.rfind("plant_", 0) == 0) {
            if (parsed.entries.empty() || parsed.entries.back().kind != AssetKind::Model) {
                return fail("\"" + key + "\" is a setting of a model");
            }
            std::vector<std::string> values;
            if (!value.empty()) {
                values.push_back(value);
            }
            while (words >> extra) {
                values.push_back(extra);
            }
            const std::string problem = CheckPlantLine(key, values);
            if (!problem.empty()) {
                return fail(problem);
            }
            std::string plant_line = key;
            for (const std::string& word : values) {
                plant_line += " " + word;
            }
            parsed.entries.back().plant_lines.push_back(plant_line);
            continue;
        }
        // A model's material block (see MaterialSettings).
        if (key == "material" || key == "material_shader" || key == "parameter" || key == "material_texture") {
            if (parsed.entries.empty() || parsed.entries.back().kind != AssetKind::Model) {
                return fail("\"" + key + "\" is a setting of a model");
            }
            AssetEntry& model = parsed.entries.back();
            if (key == "material") {
                // Takes the rest of the line: material names may hold spaces.
                std::string name = value;
                while (words >> extra) {
                    name += " " + extra;
                }
                if (name.empty()) {
                    return fail("\"material\" needs a material name of the model, or * for all");
                }
                MaterialSettings settings;
                settings.material = name;
                settings.line = line_number;
                model.materials.push_back(settings);
                continue;
            }
            if (model.materials.empty()) {
                return fail("\"" + key + "\" comes after a \"material NAME\" line");
            }
            MaterialSettings& settings = model.materials.back();
            if (value.empty()) {
                return fail("\"" + key + "\" needs a name");
            }
            if (key == "material_shader") {
                if (words >> extra) {
                    return fail("\"material_shader\" takes one name");
                }
                settings.shader = value;
            } else if (key == "parameter") {
                MaterialParameterSetting parameter;
                parameter.name = value;
                parameter.line = line_number;
                while (words >> extra) {
                    parameter.values.push_back(extra);
                }
                if (parameter.values.empty()) {
                    return fail("\"parameter " + value + "\" needs its values");
                }
                settings.parameters.push_back(parameter);
            } else {
                MaterialTextureSetting texture;
                texture.name = value;
                texture.line = line_number;
                std::string word;
                while (words >> word) {
                    std::string argument;
                    if (!(words >> argument)) {
                        return fail("\"" + word + "\" needs a value");
                    }
                    if (word == "from") {
                        if (argument != "base_color" && argument != "normal" && argument != "orm" && argument != "emissive" &&
                            argument != "occlusion") {
                            return fail("\"from\" takes one of the material's images: base_color, normal, orm, emissive, occlusion");
                        }
                        texture.from = argument;
                    } else if (word == "file") {
                        texture.file = argument;
                    } else if (word == "channels") {
                        if (!IsValidChannels(argument)) {
                            return fail("\"channels\" takes 1 to 4 of r, g, b, a, 0, 1");
                        }
                        texture.channels = argument;
                    } else if (word == "format") {
                        if (!ParseTextureFormat(argument.c_str(), texture.format)) {
                            return fail("unknown format \"" + argument + "\" (rgba8, bc1, bc3, bc4, bc5)");
                        }
                        texture.has_format = true;
                    } else if (word == "color" && (argument == "0" || argument == "1")) {
                        texture.is_color = argument == "1";
                        texture.has_color = true;
                    } else {
                        return fail("unknown word \"" + word + "\" in \"material_texture\" (from, file, channels, format, color 0|1)");
                    }
                }
                if (texture.from.empty() == texture.file.empty()) {
                    return fail("\"material_texture " + value + "\" needs either \"from SLOT\" or \"file PATH\"");
                }
                settings.textures.push_back(texture);
            }
            continue;
        }
        if (key == "texture" || key == "model" || key == "shader" || key == "sound") {
            if (value.empty() || !IsValidName(value)) {
                return fail("\"" + key + "\" needs a name of letters, digits, _ - . and /");
            }
            if (value.rfind(kSharedTextureFolder, 0) == 0) {
                return fail(std::string("names may not start with ") + kSharedTextureFolder + ": the cooker keeps models' textures there");
            }
            if (!names.insert(value).second) {
                return fail("the name \"" + value + "\" is used twice");
            }
            AssetEntry entry;
            entry.kind = key == "texture" ? AssetKind::Texture
                         : key == "model" ? AssetKind::Model
                         : key == "shader" ? AssetKind::Shader
                                           : AssetKind::Sound;
            entry.name = value;
            entry.line = line_number;
            parsed.entries.push_back(entry);
            continue;
        }
        if (parsed.entries.empty()) {
            return fail("\"" + key + "\" before any texture or model");
        }
        AssetEntry& entry = parsed.entries.back();
        const bool is_texture = entry.kind == AssetKind::Texture;
        if (entry.kind == AssetKind::Shader && key != "source") {
            return fail("unknown setting \"" + key + "\" for a shader (only source)");
        }
        if (entry.kind == AssetKind::Sound && key != "source") {
            return fail("unknown setting \"" + key + "\" for a sound (only source)");
        }
        if (value.empty()) {
            return fail("\"" + key + "\" needs a value");
        }
        if (words >> extra) {
            return fail("\"" + key + "\" takes one value");
        }
        char* end = nullptr;
        if (key == "source") {
            entry.source = value;
        } else if (key == "format" && is_texture) {
            if (!ParseTextureFormat(value.c_str(), entry.format)) {
                return fail("unknown format \"" + value + "\" (rgba8, bc1, bc3, bc4, bc5)");
            }
        } else if (key == "channels" && is_texture) {
            if (!IsValidChannels(value)) {
                return fail("\"channels\" takes 1 to 4 of r, g, b, a, 0, 1");
            }
            entry.channels = value;
        } else if (key == "color" && is_texture && (value == "0" || value == "1")) {
            entry.is_color = value == "1";
        } else if (key == "cutout" && is_texture) {
            entry.coverage_cutoff = std::strtof(value.c_str(), &end);
            if (*end != '\0' || entry.coverage_cutoff < 0.0f || entry.coverage_cutoff >= 1.0f) {
                return fail("\"cutout\" needs a number from 0 to 1");
            }
        } else if (key == "max_size") {
            const long size = std::strtol(value.c_str(), &end, 10);
            if (*end != '\0' || size < 0 || size > 16384) {
                return fail("\"max_size\" needs a whole number up to 16384");
            }
            (is_texture ? entry.max_size : entry.texture_max_size) = static_cast<int>(size);
        } else if (key == "lod" && !is_texture) {
            entry.lods.push_back(value);
        } else if (key == "keep_joint" && !is_texture) {
            if (value == "*") {
                entry.keep_all_joints = true;
            } else {
                entry.keep_joints.push_back(value);
            }
        } else if (key == "impostor" && !is_texture) {
            if (value == "bake") {
                entry.bake_impostor = true;
            } else {
                entry.impostor = value;
            }
        } else if ((key == "impostor_frames" || key == "impostor_size") && !is_texture) {
            const long number = std::strtol(value.c_str(), &end, 10);
            if (*end != '\0' || number < (key == "impostor_frames" ? 2 : 8) || number > (key == "impostor_frames" ? 32 : 4096)) {
                return fail(key == "impostor_frames" ? "\"impostor_frames\" needs a whole number from 2 to 32"
                                                     : "\"impostor_size\" needs a whole number from 8 to 4096");
            }
            (key == "impostor_frames" ? entry.impostor_frames : entry.impostor_size) = static_cast<int>(number);
        } else if (key == "impostor_keep_origin" && !is_texture && (value == "0" || value == "1")) {
            entry.impostor_keep_origin = value == "1";
        } else if ((key == "root_motion_vertical" || key == "root_motion_turn") && !is_texture && (value == "0" || value == "1")) {
            (key == "root_motion_vertical" ? entry.root_motion_vertical : entry.root_motion_turn) = value == "1";
        } else if (key == "occlusion_direct" && !is_texture) {
            entry.occlusion_direct = std::strtof(value.c_str(), &end);
            if (*end != '\0' || entry.occlusion_direct < 0.0f || entry.occlusion_direct > 1.0f) {
                return fail("\"occlusion_direct\" needs a number from 0 to 1");
            }
        } else {
            return fail("unknown setting \"" + key + "\" for a " + (is_texture ? "texture" : "model"));
        }
    }
    if (!header_seen) {
        error = "the file is empty";
        return false;
    }
    for (const AssetEntry& entry : parsed.entries) {
        if (entry.source.empty()) {
            error = "line " + std::to_string(entry.line) + ": \"" + entry.name + "\" has no source";
            return false;
        }
        if (entry.impostor_frames * entry.impostor_size > 8192) {
            error = "line " + std::to_string(entry.line) + ": \"" + entry.name + "\": impostor_frames times impostor_size is above 8192";
            return false;
        }
        for (const MaterialSettings& settings : entry.materials) {
            const AssetEntry* shader = parsed.Find(settings.shader);
            if (settings.shader.empty()) {
                error = "line " + std::to_string(settings.line) + ": material \"" + settings.material + "\" has no \"material_shader\"";
                return false;
            }
            if (shader == nullptr || shader->kind != AssetKind::Shader) {
                error = "line " + std::to_string(settings.line) + ": \"" + settings.shader + "\" is not a shader of the list";
                return false;
            }
        }
    }
    list = std::move(parsed);
    return true;
}

bool LoadAssetList(const char* path, AssetList& list, std::string& error) {
    std::string text;
    if (!ReadFileText(path, text)) {
        error = std::string("cannot open ") + path;
        return false;
    }
    if (!ParseAssetList(text, list, error)) {
        error = std::string(path) + ": " + error;
        return false;
    }
    return true;
}

CookReport CookAssets(const AssetList& list, const char* list_path, const char* source_folder, const char* cooked_folder,
                      Renderer* renderer) {
    CookReport report;
    std::error_code ec;
    const fs::file_time_type list_time = list_path != nullptr ? fs::last_write_time(list_path, ec) : fs::file_time_type::min();
    const fs::path stamp = fs::path(cooked_folder) / "cook_version.txt";
    std::string stamped;
    {
        std::ifstream stamp_file(stamp);
        std::getline(stamp_file, stamped);
    }
    const bool same_cooker = stamped == std::to_string(kCookVersion);
    TextureCooking textures;
    textures.cooked_folder = cooked_folder;
    std::vector<const AssetEntry*> impostors_to_bake;
    const auto cooked_time_is_newer = [](const fs::path& cooked, const fs::path& source) {
        std::error_code time_error;
        return fs::exists(source, time_error) && fs::last_write_time(cooked, time_error) > fs::last_write_time(source, time_error);
    };
    for (const AssetEntry& entry : list.entries) {
        const fs::path output = fs::path(cooked_folder) / CookedFileName(entry);
        if (entry.kind == AssetKind::Model && !WritePlantFile(entry, cooked_folder)) {
            report.errors.push_back(entry.name + ": cannot write its .pplant file");
        }
        // Up to date when the cooked file is newer than the list and every source, and a
        // model's textures are all there.
        bool fresh = same_cooker && fs::exists(output, ec);
        if (fresh) {
            const fs::file_time_type cooked_time = fs::last_write_time(output, ec);
            std::vector<std::string> sources;
            if (entry.kind == AssetKind::Shader) {
                fresh = fresh && cooked_time_is_newer(output, ShaderSourcePath(entry, source_folder));
            } else {
                sources.push_back(entry.source);
            }
            for (const MaterialSettings& settings : entry.materials) {
                const AssetEntry* shader = list.Find(settings.shader);
                fresh = fresh && shader != nullptr && cooked_time_is_newer(output, ShaderSourcePath(*shader, source_folder));
            }
            sources.insert(sources.end(), entry.lods.begin(), entry.lods.end());
            if (!entry.impostor.empty()) {
                sources.push_back(entry.impostor);
            }
            ModelFileHead head;
            if (entry.kind == AssetKind::Model) {
                fresh = fresh && ReadCookedModelHead(output, head);
                sources.insert(sources.end(), head.image_sources.begin(), head.image_sources.end());
            }
            fresh = fresh && (list_path == nullptr || cooked_time > list_time);
            for (const std::string& source : sources) {
                const fs::path path = fs::path(source_folder) / source;
                fresh = fresh && fs::exists(path, ec) && cooked_time > fs::last_write_time(path, ec);
            }
            for (const std::string& texture : head.textures) {
                fresh = fresh && fs::exists(fs::path(cooked_folder) / (texture + ".ptex"), ec);
            }
        }
        if (fresh) {
            ++report.up_to_date;
            continue;
        }
        std::string error;
        const bool ok = entry.kind == AssetKind::Texture  ? CookTexture(entry, source_folder, output, error)
                        : entry.kind == AssetKind::Shader ? CookShader(entry, source_folder, output, error)
                        : entry.kind == AssetKind::Sound  ? CookSound(entry, source_folder, output, error)
                                                          : CookModel(list, entry, source_folder, output, report.blended_materials, textures, error);
        if (ok) {
            ++report.cooked;
            if (entry.kind == AssetKind::Model && entry.bake_impostor) {
                impostors_to_bake.push_back(&entry);
            }
        } else {
            report.errors.push_back(entry.name + ": " + error);
        }
    }
    report.textures_cooked = textures.cooked;
    report.textures_reused = textures.reused;

    // The shared textures the list's models use now (those that failed keep their old cooked
    // file and its textures).
    std::set<std::string> used_by_list;
    for (const AssetEntry& entry : list.entries) {
        ModelFileHead head;
        if (entry.kind != AssetKind::Model || !ReadCookedModelHead(fs::path(cooked_folder) / CookedFileName(entry), head)) {
            continue;
        }
        for (const std::string& texture : head.textures) {
            const std::uintmax_t size = fs::file_size(fs::path(cooked_folder) / (texture + ".ptex"), ec);
            report.texture_bytes_as_copies += ec ? 0 : size;
            if (used_by_list.insert(texture).second) {
                report.shared_texture_bytes += ec ? 0 : size;
            }
        }
    }
    report.shared_texture_count = static_cast<int>(used_by_list.size());
    // Every model file in the cooked folder (of this list or any other cooked into it) and the
    // textures it names: the folder's index. Textures that none names are left from images that
    // changed, and go.
    ModelTextureIndex index;
    std::set<std::string> used;
    for (fs::recursive_directory_iterator it(cooked_folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file() || it->path().extension() != ".pmodel") {
            continue;
        }
        std::vector<IndexedTexture>& listed = index[fs::relative(it->path(), cooked_folder, ec).replace_extension().generic_string()];
        ModelFileHead head;
        if (!ReadCookedModelHead(it->path(), head)) {
            continue;  // an older model file: its images are inside it
        }
        for (const std::string& texture : head.textures) {
            const std::uintmax_t size = fs::file_size(fs::path(cooked_folder) / (texture + ".ptex"), ec);
            listed.push_back({texture, ec ? 0 : static_cast<std::uint64_t>(size)});
            used.insert(texture);
        }
    }
    const fs::path shared_folder = fs::path(cooked_folder) / kSharedTextureFolder;
    std::vector<fs::path> unused;
    for (fs::directory_iterator it(shared_folder, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path& path = it->path();
        const std::string name = std::string(kSharedTextureFolder) + path.stem().string();
        if (it->is_regular_file() && ((path.extension() == ".ptex" && used.count(name) == 0) || path.extension() == ".part")) {
            unused.push_back(path);  // also .part files left by a stopped cook
        }
    }
    for (const fs::path& path : unused) {
        if (fs::remove(path, ec) && path.extension() == ".ptex") {
            ++report.textures_removed;
        }
    }
    const fs::path index_path = fs::path(cooked_folder) / kModelTextureIndex;
    const fs::path index_part = fs::path(cooked_folder) / (std::string(kModelTextureIndex) + ".part");
    fs::create_directories(index_path.parent_path(), ec);
    {
        std::ofstream file(index_part, std::ios::binary);
        file << WriteModelTextureIndex(index);
        if (!file) {
            report.errors.push_back("cannot write " + index_part.string());
        }
    }
    fs::rename(index_part, index_path, ec);
    // With every file of the cooked folder in place, the impostors the cooker bakes.
    if (!impostors_to_bake.empty()) {
        if (renderer != nullptr) {
            BakeCookedImpostors(impostors_to_bake, cooked_folder, *renderer, report);
        } else {
            RendererConfig config;
            config.headless = true;
            config.width = 64;
            config.height = 64;
            config.msaa_samples = 1;
            Renderer own(config);
            BakeCookedImpostors(impostors_to_bake, cooked_folder, own, report);
        }
    }
    fs::create_directories(cooked_folder, ec);
    std::ofstream(stamp) << kCookVersion << "\n";
    return report;
}

bool PackAssets(const char* cooked_folder, const char* archive_path, std::string& error) {
    std::vector<std::pair<std::string, fs::path>> files;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(cooked_folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file()) {
            files.emplace_back(fs::relative(it->path(), cooked_folder, ec).generic_string(), it->path());
        }
    }
    if (ec) {
        error = std::string("cannot read ") + cooked_folder;
        return false;
    }
    std::sort(files.begin(), files.end());
    // Header, then a table of (name hash, offset, size), then the files.
    std::ofstream archive(archive_path, std::ios::binary);
    if (!archive) {
        error = std::string("cannot write ") + archive_path;
        return false;
    }
    const char magic[8] = {'P', 'O', 'L', 'I', 'P', 'A', 'K', '1'};
    archive.write(magic, 8);
    const std::uint32_t count = static_cast<std::uint32_t>(files.size());
    archive.write(reinterpret_cast<const char*>(&count), 4);
    // The table from the files' sizes; the files are then copied one by one (a streamed
    // world's patches add up to hundreds of megabytes).
    std::uint64_t offset = 12 + static_cast<std::uint64_t>(count) * 24;
    std::set<std::uint64_t> hashes;
    for (size_t i = 0; i < files.size(); ++i) {
        const std::uint64_t hash = HashName(files[i].first);
        if (!hashes.insert(hash).second) {
            error = "two names give the same hash: " + files[i].first;
            return false;
        }
        const std::uint64_t size = fs::file_size(files[i].second, ec);
        if (ec) {
            error = "cannot read " + files[i].second.string();
            return false;
        }
        archive.write(reinterpret_cast<const char*>(&hash), 8);
        archive.write(reinterpret_cast<const char*>(&offset), 8);
        archive.write(reinterpret_cast<const char*>(&size), 8);
        offset += size;
    }
    std::vector<std::uint8_t> content;
    for (const auto& [name, path] : files) {
        if (!ReadFileBytes(path, content)) {
            error = "cannot read " + path.string();
            return false;
        }
        archive.write(reinterpret_cast<const char*>(content.data()), static_cast<std::streamsize>(content.size()));
    }
    if (!archive) {
        error = std::string("cannot write ") + archive_path;
        return false;
    }
    return true;
}

} // namespace poligon
