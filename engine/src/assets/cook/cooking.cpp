// The asset list, cooking sources into cooked files, and packing them into an archive
// (poligon/assets/cooking.h).
#include "poligon/assets/cooking.h"

#include "poligon/animation/animation_build.h"
#include "poligon/assets/model_import.h"
#include "poligon/render/impostor.h"
#include "../asset_format.h"

namespace poligon {

using namespace asset_format;

namespace {

std::string CookedFileName(const AssetEntry& entry) {
    return entry.name + (entry.kind == AssetKind::Texture ? ".ptex" : ".pmodel");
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
        if (GetModelFileVersion(bytes.data(), bytes.size()) != 6) {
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

bool CookModel(const AssetEntry& entry, const fs::path& source_folder, const fs::path& output, std::vector<std::string>& blended,
               TextureCooking& textures, std::string& error) {
    Model model;
    if (!LoadModelFromFile((source_folder / entry.source).string().c_str(), model, error)) {
        return false;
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
    Writer writer;
    const std::string header = kModelFileHeader;
    writer.data.insert(writer.data.end(), header.begin(), header.end());
    WriteModelFileHead(writer, head);
    WriteModelData(writer, model);
    // The skeleton and clips, built by ozz-animation and stored as its archive, so that
    // loading needs no building (empty when the model has no clips).
    std::vector<std::uint8_t> animation_archive;
    if (!model.animations.empty() && !model.skeleton.joints.empty()) {
        animation_archive = BuildAnimationSet(model.skeleton, model.animations)->SaveArchive();
    }
    writer.Array(animation_archive);
    writer.Array(slots);
    // Simpler levels: mesh data only.
    writer.Raw(static_cast<std::uint32_t>(entry.lods.size()));
    for (const std::string& lod : entry.lods) {
        Model simpler;
        if (!LoadModelFromFile((source_folder / lod).string().c_str(), simpler, error, false)) {
            error = lod + ": " + error;
            return false;
        }
        WriteModelData(writer, simpler);
    }
    // The impostor's two images, compressed with their alpha (BC3).
    writer.Raw(static_cast<std::uint8_t>(entry.impostor.empty() ? 0 : 1));
    if (!entry.impostor.empty()) {
        Impostor impostor;
        if (!LoadImpostor((source_folder / entry.impostor).string().c_str(), impostor, error)) {
            return false;
        }
        writer.Raw(static_cast<std::int32_t>(impostor.frames_per_side));
        writer.Raw(impostor.center);
        writer.Raw(impostor.radius);
        WriteImage(writer, CompressModelImage(impostor.color, TextureFormat::Bc3, true, 0.5f, 0));
        WriteImage(writer, CompressModelImage(impostor.normal, TextureFormat::Bc3, false, 0.0f, 0));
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

bool CookTexture(const AssetEntry& entry, const fs::path& source_folder, const fs::path& output, std::string& error) {
    Image image;
    if (!LoadImageFromFile((source_folder / entry.source).string().c_str(), image, error)) {
        return false;
    }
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
        if (key == "texture" || key == "model") {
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
            entry.kind = key == "texture" ? AssetKind::Texture : AssetKind::Model;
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
        } else if (key == "impostor" && !is_texture) {
            entry.impostor = value;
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

CookReport CookAssets(const AssetList& list, const char* list_path, const char* source_folder, const char* cooked_folder) {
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
    for (const AssetEntry& entry : list.entries) {
        const fs::path output = fs::path(cooked_folder) / CookedFileName(entry);
        // Up to date when the cooked file is newer than the list and every source, and a
        // model's textures are all there.
        bool fresh = same_cooker && fs::exists(output, ec);
        if (fresh) {
            const fs::file_time_type cooked_time = fs::last_write_time(output, ec);
            std::vector<std::string> sources = {entry.source};
            sources.insert(sources.end(), entry.lods.begin(), entry.lods.end());
            if (!entry.impostor.empty()) {
                sources.push_back(entry.impostor);
            }
            ModelFileHead head;
            if (entry.kind == AssetKind::Model) {
                fresh = ReadCookedModelHead(output, head);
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
        const bool ok = entry.kind == AssetKind::Texture ? CookTexture(entry, source_folder, output, error)
                                                         : CookModel(entry, source_folder, output, report.blended_materials, textures, error);
        if (ok) {
            ++report.cooked;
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
