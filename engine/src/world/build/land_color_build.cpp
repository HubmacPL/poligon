// Cooking the land's color (poligon/world/land_color_build.h). Tool side (poligon_world_build).
#include "poligon/world/land_color_build.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <list>
#include <map>
#include <memory>

#include <stb_dxt.h>
#include <stb_image.h>

#include "poligon/core/binary_io.h"
#include "poligon/world/land.h"
#include "poligon/world/level.h"

namespace poligon {

namespace {

namespace fs = std::filesystem;

// Changes what is cooked from the same settings: cooked again.
constexpr std::uint64_t kColorCookVersion = 1;

std::uint64_t HashBytes(std::uint64_t hash, const void* data, size_t size) {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    for (size_t i = 0; i < size; ++i) {
        hash = (hash ^ bytes[i]) * 1099511628211ull;
    }
    return hash;
}

template <typename T>
std::uint64_t HashValue(std::uint64_t hash, const T& value) {
    return HashBytes(hash, &value, sizeof(T));
}

// A picture over a rectangle of the land, meters from its first point.
struct Source {
    std::string path;
    float x0 = 0.0f;
    float z0 = 0.0f;
    float x1 = 0.0f;
    float z1 = 0.0f;
};

std::vector<Source> ListSources(const Level& level, const LandInfo& land) {
    std::vector<Source> sources;
    for (const LevelLandColorTile& tile : level.land.color_tiles) {
        sources.push_back({level.GetPath(tile.file), tile.x0, tile.z0, tile.x1, tile.z1});
    }
    if (!level.land.color.empty()) {
        sources.push_back({level.GetPath(level.land.color), 0.0f, 0.0f, land.size_x, land.size_z});  // tiles first: they lie over it
    }
    return sources;
}

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

// A picture as RGBA, row by row.
struct Picture {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> pixels;
};

template <typename T>
T ReadLittle(const std::vector<std::uint8_t>& bytes, size_t at) {
    T value{};
    if (at + sizeof(T) <= bytes.size()) {
        std::memcpy(&value, bytes.data() + at, sizeof(T));
    }
    return value;
}

// A TIFF of 8-bit RGB or RGBA (or gray), uncompressed, in strips, little-endian: what a game's script writes.
// With `pixels` false only its size.
bool LoadTiffColor(const std::string& path, Picture& picture, bool pixels, std::string& error) {
    std::vector<std::uint8_t> bytes;
    if (!ReadFileBytes(path, bytes)) {
        error = "cannot open " + path;
        return false;
    }
    const auto fail = [&](const char* what) {
        error = path + ": " + what;
        return false;
    };
    if (bytes.size() < 8 || bytes[0] != 'I' || bytes[1] != 'I' || ReadLittle<std::uint16_t>(bytes, 2) != 42) {
        return fail("not a little-endian TIFF file");
    }
    const size_t directory = ReadLittle<std::uint32_t>(bytes, 4);
    const std::uint16_t entry_count = ReadLittle<std::uint16_t>(bytes, directory);
    std::map<std::uint16_t, std::vector<std::uint32_t>> tags;
    for (std::uint16_t i = 0; i < entry_count; ++i) {
        const size_t at = directory + 2u + static_cast<size_t>(i) * 12u;
        const std::uint16_t tag = ReadLittle<std::uint16_t>(bytes, at);
        const std::uint16_t type = ReadLittle<std::uint16_t>(bytes, at + 2);
        const std::uint32_t count = ReadLittle<std::uint32_t>(bytes, at + 4);
        if ((type != 3 && type != 4) || count > (1u << 24)) {
            continue;
        }
        const size_t size = type == 3 ? 2u : 4u;
        const size_t values = static_cast<size_t>(count) * size <= 4u ? at + 8 : ReadLittle<std::uint32_t>(bytes, at + 8);
        std::vector<std::uint32_t>& list = tags[tag];
        for (std::uint32_t k = 0; k < count; ++k) {
            list.push_back(type == 3 ? ReadLittle<std::uint16_t>(bytes, values + k * 2u) : ReadLittle<std::uint32_t>(bytes, values + k * 4u));
        }
    }
    const auto single = [&](std::uint16_t tag, std::uint32_t fallback) { return tags.count(tag) != 0 && !tags[tag].empty() ? tags[tag][0] : fallback; };
    const std::uint32_t width = single(256, 0);
    const std::uint32_t height = single(257, 0);
    const std::uint32_t channels = single(277, 1);
    if (width < 1 || height < 1 || width > 200000 || height > 200000) {
        return fail("the image size is missing or unreasonable");
    }
    if ((channels != 1 && channels != 3 && channels != 4) || single(258, 8) != 8 || single(339, 1) != 1) {
        return fail("expected 8-bit gray, RGB or RGBA");
    }
    if (single(259, 1) != 1 || single(284, 1) != 1) {
        return fail("the file is compressed, or its channels are stored apart; only uncompressed, interleaved files are read");
    }
    picture.width = static_cast<int>(width);
    picture.height = static_cast<int>(height);
    if (!pixels) {
        return true;
    }
    const std::vector<std::uint32_t>& offsets = tags[273];
    const std::vector<std::uint32_t>& sizes = tags[279];
    if (offsets.empty() || offsets.size() != sizes.size()) {
        return fail("the file is not stored in strips");
    }
    std::vector<std::uint8_t> packed;
    packed.reserve(static_cast<size_t>(width) * height * channels);
    for (size_t strip = 0; strip < offsets.size(); ++strip) {
        if (static_cast<size_t>(offsets[strip]) + sizes[strip] > bytes.size()) {
            return fail("the file is cut short");
        }
        packed.insert(packed.end(), bytes.begin() + offsets[strip], bytes.begin() + offsets[strip] + sizes[strip]);
    }
    if (packed.size() < static_cast<size_t>(width) * height * channels) {
        return fail("its strips hold fewer pixels than the image");
    }
    bytes.clear();
    bytes.shrink_to_fit();
    picture.pixels.resize(static_cast<size_t>(width) * height * 4);
    for (size_t i = 0; i < static_cast<size_t>(width) * height; ++i) {
        const std::uint8_t* from = packed.data() + i * channels;
        std::uint8_t* to = picture.pixels.data() + i * 4;
        to[0] = from[0];
        to[1] = channels >= 3 ? from[1] : from[0];
        to[2] = channels >= 3 ? from[2] : from[0];
        to[3] = channels == 4 ? from[3] : 255;
    }
    return true;
}

bool IsTiff(const std::string& path) {
    const std::string extension = Lower(fs::path(path).extension().string());
    return extension == ".tif" || extension == ".tiff";
}

// Its size without its pixels.
bool PictureSize(const std::string& path, int& width, int& height, std::string& error) {
    if (IsTiff(path)) {
        Picture picture;
        if (!LoadTiffColor(path, picture, false, error)) {
            return false;
        }
        width = picture.width;
        height = picture.height;
        return true;
    }
    int channels = 0;
    if (stbi_info(path.c_str(), &width, &height, &channels) == 0) {
        error = path + ": " + (stbi_failure_reason() != nullptr ? stbi_failure_reason() : "cannot read the picture");
        return false;
    }
    return true;
}

bool LoadPicture(const std::string& path, Picture& picture, std::string& error) {
    if (IsTiff(path)) {
        return LoadTiffColor(path, picture, true, error);
    }
    int channels = 0;
    stbi_uc* pixels = stbi_load(path.c_str(), &picture.width, &picture.height, &channels, 4);
    if (pixels == nullptr) {
        error = path + ": " + (stbi_failure_reason() != nullptr ? stbi_failure_reason() : "cannot read the picture");
        return false;
    }
    picture.pixels.assign(pixels, pixels + static_cast<size_t>(picture.width) * static_cast<size_t>(picture.height) * 4);
    stbi_image_free(pixels);
    return true;
}

// Pictures held while they are used, the least recently used let go past the budget.
class PictureCache {
public:
    explicit PictureCache(size_t budget) : budget_(budget) {}

    const Picture* Get(const std::string& path, std::string& error) {
        const auto found = held_.find(path);
        if (found != held_.end()) {
            order_.remove(path);
            order_.push_front(path);
            return found->second.get();
        }
        auto picture = std::make_unique<Picture>();
        if (!LoadPicture(path, *picture, error)) {
            return nullptr;
        }
        ++loads;
        bytes_ += picture->pixels.size();
        held_[path] = std::move(picture);
        order_.push_front(path);
        while (bytes_ > budget_ && order_.size() > 1) {
            const std::string oldest = order_.back();
            order_.pop_back();
            bytes_ -= held_[oldest]->pixels.size();
            held_.erase(oldest);
        }
        peak = std::max(peak, bytes_);
        return held_[path].get();
    }
    size_t GetBytes() const { return bytes_; }

    int loads = 0;
    size_t peak = 0;

private:
    size_t budget_;
    size_t bytes_ = 0;
    std::map<std::string, std::unique_ptr<Picture>> held_;
    std::list<std::string> order_;
};

// The picture's color at a place inside its rectangle, blended between its four nearest pixels.
void SamplePicture(const Picture& picture, const Source& source, float x, float z, float color[3]) {
    const float u = (x - source.x0) / (source.x1 - source.x0) * static_cast<float>(picture.width) - 0.5f;
    const float v = (z - source.z0) / (source.z1 - source.z0) * static_cast<float>(picture.height) - 0.5f;
    const float fu = std::floor(u);
    const float fv = std::floor(v);
    const float tu = u - fu;
    const float tv = v - fv;
    const int x0 = std::clamp(static_cast<int>(fu), 0, picture.width - 1);
    const int y0 = std::clamp(static_cast<int>(fv), 0, picture.height - 1);
    const int x1 = std::clamp(static_cast<int>(fu) + 1, 0, picture.width - 1);
    const int y1 = std::clamp(static_cast<int>(fv) + 1, 0, picture.height - 1);
    const auto at = [&](int px, int py, int c) {
        return static_cast<float>(picture.pixels[(static_cast<size_t>(py) * static_cast<size_t>(picture.width) + static_cast<size_t>(px)) * 4 + static_cast<size_t>(c)]);
    };
    for (int c = 0; c < 3; ++c) {
        const float top = at(x0, y0, c) + (at(x1, y0, c) - at(x0, y0, c)) * tu;
        const float bottom = at(x0, y1, c) + (at(x1, y1, c) - at(x0, y1, c)) * tu;
        color[c] = top + (bottom - top) * tv;
    }
}

// Interleaves the bits of x and z: patches in this order keep near ones together.
std::uint64_t ZOrder(int x, int z) {
    std::uint64_t key = 0;
    for (int bit = 0; bit < 16; ++bit) {
        key |= (static_cast<std::uint64_t>((x >> bit) & 1) << (2 * bit)) | (static_cast<std::uint64_t>((z >> bit) & 1) << (2 * bit + 1));
    }
    return key;
}

// Half the size: each pixel the average of up to four, its color weighed by its coverage (alpha).
std::vector<std::uint8_t> HalveByCoverage(const std::vector<std::uint8_t>& pixels, int width, int height, int& out_width, int& out_height) {
    out_width = std::max(width / 2, 1);
    out_height = std::max(height / 2, 1);
    std::vector<std::uint8_t> half(static_cast<size_t>(out_width) * static_cast<size_t>(out_height) * 4);
    for (int y = 0; y < out_height; ++y) {
        for (int x = 0; x < out_width; ++x) {
            float color[3] = {0.0f, 0.0f, 0.0f};
            float alpha = 0.0f;
            for (int k = 0; k < 4; ++k) {
                const int sx = std::min(2 * x + (k & 1), width - 1);
                const int sy = std::min(2 * y + (k >> 1), height - 1);
                const std::uint8_t* p = pixels.data() + (static_cast<size_t>(sy) * static_cast<size_t>(width) + static_cast<size_t>(sx)) * 4;
                const float a = static_cast<float>(p[3]);
                for (int c = 0; c < 3; ++c) {
                    color[c] += static_cast<float>(p[c]) * a;
                }
                alpha += a;
            }
            std::uint8_t* to = half.data() + (static_cast<size_t>(y) * static_cast<size_t>(out_width) + static_cast<size_t>(x)) * 4;
            for (int c = 0; c < 3; ++c) {
                to[c] = static_cast<std::uint8_t>(alpha > 0.0f ? std::lround(color[c] / alpha) : 0);
            }
            to[3] = static_cast<std::uint8_t>(std::lround(alpha / 4.0f));
        }
    }
    return half;
}

// One 4 x 4 block as BC1: transparent where it is mostly uncovered, else opaque, its uncovered pixels given
// the covered ones' mean color. The two end colors are kept in the order of BC1's four-color mode (the
// first above the second), in which no index means transparent.
void EncodeBlock(const std::uint8_t block[64], std::uint8_t out[8]) {
    int covered = 0;
    float mean[3] = {0.0f, 0.0f, 0.0f};
    for (int i = 0; i < 16; ++i) {
        if (block[i * 4 + 3] >= 128) {
            ++covered;
            for (int c = 0; c < 3; ++c) {
                mean[c] += static_cast<float>(block[i * 4 + c]);
            }
        }
    }
    if (covered < 8) {
        std::memset(out, 0, 8);
        out[4] = out[5] = out[6] = out[7] = 0xFF;  // two equal end colors: three-color mode, index 3 transparent
        return;
    }
    std::uint8_t opaque[64];
    for (int i = 0; i < 16; ++i) {
        const bool here = block[i * 4 + 3] >= 128;
        for (int c = 0; c < 3; ++c) {
            opaque[i * 4 + c] = here ? block[i * 4 + c] : static_cast<std::uint8_t>(std::lround(mean[c] / static_cast<float>(covered)));
        }
        opaque[i * 4 + 3] = 255;
    }
    stb_compress_dxt_block(out, opaque, 0, STB_DXT_HIGHQUAL);
    const std::uint16_t first = static_cast<std::uint16_t>(out[0] | (out[1] << 8));
    const std::uint16_t second = static_cast<std::uint16_t>(out[2] | (out[3] << 8));
    std::uint32_t indices = static_cast<std::uint32_t>(out[4]) | (static_cast<std::uint32_t>(out[5]) << 8) | (static_cast<std::uint32_t>(out[6]) << 16) |
                            (static_cast<std::uint32_t>(out[7]) << 24);
    if (first == second) {
        indices = 0;  // one color: every pixel the first
    } else if (first < second) {
        // Swap the end colors; the indices follow: 0 <-> 1, 2 <-> 3.
        out[0] = static_cast<std::uint8_t>(second & 0xFF);
        out[1] = static_cast<std::uint8_t>(second >> 8);
        out[2] = static_cast<std::uint8_t>(first & 0xFF);
        out[3] = static_cast<std::uint8_t>(first >> 8);
        indices ^= 0x55555555u;
    }
    out[4] = static_cast<std::uint8_t>(indices & 0xFF);
    out[5] = static_cast<std::uint8_t>((indices >> 8) & 0xFF);
    out[6] = static_cast<std::uint8_t>((indices >> 16) & 0xFF);
    out[7] = static_cast<std::uint8_t>((indices >> 24) & 0xFF);
}

std::vector<std::uint8_t> EncodeLevel(const std::vector<std::uint8_t>& pixels, int width, int height) {
    const int blocks_x = (width + 3) / 4;
    const int blocks_y = (height + 3) / 4;
    std::vector<std::uint8_t> bytes(static_cast<size_t>(blocks_x) * static_cast<size_t>(blocks_y) * 8);
    std::uint8_t block[64];
    for (int by = 0; by < blocks_y; ++by) {
        for (int bx = 0; bx < blocks_x; ++bx) {
            for (int i = 0; i < 16; ++i) {
                const int x = std::min(bx * 4 + (i & 3), width - 1);
                const int y = std::min(by * 4 + (i >> 2), height - 1);
                std::memcpy(block + i * 4, pixels.data() + (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4, 4);
            }
            EncodeBlock(block, bytes.data() + (static_cast<size_t>(by) * static_cast<size_t>(blocks_x) + static_cast<size_t>(bx)) * 8);
        }
    }
    return bytes;
}

// Mipmap levels of a layer `side` pixels on a side: each a multiple of 4 (a block-compressed copy of a level
// covers whole blocks), down to 4 x 4.
int CountLevels(int side) {
    int levels = 1;
    while (side % 8 == 0 && side / 2 >= 4) {
        side /= 2;
        ++levels;
    }
    return levels;
}

CompressedImage EncodeLayer(std::vector<std::uint8_t> pixels, int side, int levels) {
    CompressedImage image;
    image.format = TextureFormat::Bc1;
    image.is_color = true;
    image.width = side;
    image.height = side;
    int width = side;
    int height = side;
    for (int level = 0; level < levels; ++level) {
        image.levels.push_back(EncodeLevel(pixels, width, height));
        if (level + 1 < levels) {
            int next_width = 0;
            int next_height = 0;
            pixels = HalveByCoverage(pixels, width, height, next_width, next_height);
            width = next_width;
            height = next_height;
        }
    }
    return image;
}

bool WriteFile(const fs::path& path, const std::vector<std::uint8_t>& bytes) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    const fs::path temporary = path.string() + ".part";
    {
        std::ofstream file(temporary, std::ios::binary);
        if (!file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
            return false;
        }
    }
    fs::rename(temporary, path, ec);
    return !ec;
}

// The bytes of a texture file (SaveCompressedImage's), made in memory through a file.
bool SaveLayer(const fs::path& path, const CompressedImage& image, size_t& written) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    if (!SaveCompressedImage(path.string().c_str(), image)) {
        return false;
    }
    written += static_cast<size_t>(fs::file_size(path, ec));
    return true;
}

} // namespace

bool HasLevelColor(const Level& level) {
    return !level.land.color.empty() || !level.land.color_tiles.empty();
}

std::uint64_t HashLevelColor(const Level& level, const LandInfo& land) {
    std::uint64_t hash = 1469598103934665603ull;
    hash = HashValue(hash, kColorCookVersion);
    hash = HashValue(hash, level.land.color_spacing);
    hash = HashValue(hash, level.land.color_background);
    hash = HashValue(hash, land.grid.patch_size);
    hash = HashValue(hash, land.grid.patch_count_x);
    hash = HashValue(hash, land.grid.patch_count_z);
    hash = HashValue(hash, land.size_x);
    hash = HashValue(hash, land.size_z);
    for (const Source& source : ListSources(level, land)) {
        hash = HashBytes(hash, source.path.data(), source.path.size());
        hash = HashValue(hash, source.x0);
        hash = HashValue(hash, source.z0);
        hash = HashValue(hash, source.x1);
        hash = HashValue(hash, source.z1);
        // A picture's size and time of change, not its bytes: twelve gigabytes are not read to see whether
        // they changed.
        std::error_code ec;
        const std::uintmax_t size = fs::file_size(source.path, ec);
        const auto changed = fs::last_write_time(source.path, ec).time_since_epoch().count();
        hash = HashValue(hash, size);
        hash = HashValue(hash, changed);
    }
    return hash;
}

bool IsLevelColorCooked(const Level& level, const LandInfo& land, const char* cooked_folder) {
    if (!HasLevelColor(level)) {
        return !fs::exists(fs::path(cooked_folder) / GetLandColorInfoFile(level.world));
    }
    std::vector<std::uint8_t> bytes;
    LandColorInfo info;
    std::string error;
    return ReadFileBytes(fs::path(cooked_folder) / GetLandColorInfoFile(level.world), bytes) && ReadLandColorInfo(bytes, info, error) &&
           info.settings_hash == HashLevelColor(level, land);
}

bool CookLandColor(const Level& level, const LandInfo& land, const char* cooked_folder, bool& cooked, std::string& error, LandColorCookStats* stats,
                   const LandColorCookSettings& settings) {
    cooked = false;
    const auto start = std::chrono::steady_clock::now();
    const fs::path folder(cooked_folder);
    const fs::path info_path = folder / GetLandColorInfoFile(level.world);
    if (!HasLevelColor(level)) {
        std::error_code ec;
        fs::remove(info_path, ec);  // no color: none is read
        return true;
    }
    if (IsLevelColorCooked(level, land, cooked_folder)) {
        return true;
    }
    const std::vector<Source> sources = ListSources(level, land);
    const float spacing = level.land.color_spacing;
    const double pixels_per_patch = land.grid.patch_size / static_cast<double>(spacing);
    const int inner = static_cast<int>(std::lround(pixels_per_patch));
    if (!(spacing > 0.0f) || std::fabs(pixels_per_patch - inner) > 1e-6 || inner < 4 || inner % 4 != 0 || inner > 4096) {
        error = "land.color_spacing must cut a patch (" + std::to_string(land.grid.patch_size) + " m) into a whole number of pixels, a multiple of 4, at most 4096";
        return false;
    }
    const double ratio = static_cast<double>(level.land.color_background) / static_cast<double>(spacing);
    const int factor = static_cast<int>(std::lround(ratio));
    if (std::fabs(ratio - factor) > 1e-6 || factor < 1 || inner % factor != 0) {
        error = "land.color_background must be a whole multiple of land.color_spacing that divides a patch's pixels (" + std::to_string(inner) + ")";
        return false;
    }
    // Each picture's size (and its pixel's meters) without reading it, and none larger than the budget.
    float finest = spacing;
    for (const Source& source : sources) {
        int width = 0;
        int height = 0;
        if (!PictureSize(source.path, width, height, error)) {
            return false;
        }
        if (static_cast<size_t>(width) * static_cast<size_t>(height) * 4 > settings.memory_budget) {
            error = source.path + ": " + std::to_string(width) + " x " + std::to_string(height) +
                    " pixels do not fit in the memory a land's color is cooked with; cut it into tiles (land.color_tile)";
            return false;
        }
        finest = std::min(finest, std::min((source.x1 - source.x0) / static_cast<float>(width), (source.z1 - source.z0) / static_cast<float>(height)));
    }
    // Up to 4 x 4 samples of a finer picture into one pixel.
    const int samples = std::clamp(static_cast<int>(std::lround(spacing / std::max(finest, 1e-6f))), 1, 4);

    LandColorInfo info;
    info.settings_hash = HashLevelColor(level, land);
    info.patches_x = land.grid.patch_count_x;
    info.patches_z = land.grid.patch_count_z;
    info.patch_size = land.grid.patch_size;
    info.spacing = spacing;
    info.layer_pixels = GetLandColorLayerPixels(inner);
    info.margin = (info.layer_pixels - inner) / 2;
    info.levels = CountLevels(info.layer_pixels);
    info.has_patch.assign(static_cast<size_t>(info.patches_x) * static_cast<size_t>(info.patches_z), 0);
    info.background_spacing = level.land.color_background;
    info.background_tiles_x = (info.patches_x + factor - 1) / factor;
    info.background_tiles_z = (info.patches_z + factor - 1) / factor;
    const int side = info.layer_pixels;
    // The background over every tile: patches of inner / factor pixels each, straight color and coverage.
    const int background_width = info.background_tiles_x * inner;
    const int background_height = info.background_tiles_z * inner;
    std::vector<std::uint8_t> background(static_cast<size_t>(background_width) * static_cast<size_t>(background_height) * 4, 0);

    std::vector<PatchCoord> order;
    for (int z = 0; z < info.patches_z; ++z) {
        for (int x = 0; x < info.patches_x; ++x) {
            order.push_back({x, z});
        }
    }
    std::sort(order.begin(), order.end(), [](PatchCoord a, PatchCoord b) { return ZOrder(a.x, a.z) < ZOrder(b.x, b.z); });

    PictureCache cache(settings.memory_budget);
    LandColorCookStats counted;
    const size_t layer_bytes = static_cast<size_t>(side) * static_cast<size_t>(side) * 4;
    std::vector<std::uint8_t> pixels(layer_bytes);
    std::vector<const Picture*> pictures(sources.size(), nullptr);
    for (const PatchCoord patch : order) {
        // The patch's corner on the land and the pictures over it (and its rim).
        const float corner_x = static_cast<float>(static_cast<double>(patch.x) * land.grid.patch_size);
        const float corner_z = static_cast<float>(static_cast<double>(patch.z) * land.grid.patch_size);
        const float rim = static_cast<float>(info.margin) * spacing;
        std::vector<size_t> over;
        for (size_t s = 0; s < sources.size(); ++s) {
            const Source& source = sources[s];
            if (source.x0 < corner_x + static_cast<float>(land.grid.patch_size) + rim && source.x1 > corner_x - rim &&
                source.z0 < corner_z + static_cast<float>(land.grid.patch_size) + rim && source.z1 > corner_z - rim) {
                over.push_back(s);
            }
        }
        if (over.empty()) {
            continue;
        }
        for (const size_t s : over) {
            pictures[s] = cache.Get(sources[s].path, error);
            if (pictures[s] == nullptr) {
                return false;
            }
        }
        bool any = false;
        for (int y = 0; y < side; ++y) {
            for (int x = 0; x < side; ++x) {
                float sum[3] = {0.0f, 0.0f, 0.0f};
                int hits = 0;
                for (int sy = 0; sy < samples; ++sy) {
                    for (int sx = 0; sx < samples; ++sx) {
                        const float px = corner_x + (static_cast<float>(x - info.margin) + (static_cast<float>(sx) + 0.5f) / static_cast<float>(samples)) * spacing;
                        const float pz = corner_z + (static_cast<float>(y - info.margin) + (static_cast<float>(sy) + 0.5f) / static_cast<float>(samples)) * spacing;
                        // The first picture over the place: tiles before the whole land's.
                        for (const size_t s : over) {
                            const Source& source = sources[s];
                            if (px >= source.x0 && px < source.x1 && pz >= source.z0 && pz < source.z1) {
                                float color[3];
                                SamplePicture(*pictures[s], source, px, pz, color);
                                for (int c = 0; c < 3; ++c) {
                                    sum[c] += color[c];
                                }
                                ++hits;
                                break;
                            }
                        }
                    }
                }
                std::uint8_t* to = pixels.data() + (static_cast<size_t>(y) * static_cast<size_t>(side) + static_cast<size_t>(x)) * 4;
                for (int c = 0; c < 3; ++c) {
                    to[c] = static_cast<std::uint8_t>(hits > 0 ? std::clamp(std::lround(sum[c] / static_cast<float>(hits)), 0L, 255L) : 0);
                }
                to[3] = static_cast<std::uint8_t>(std::lround(255.0f * static_cast<float>(hits) / static_cast<float>(samples * samples)));
                any = any || hits > 0;
            }
        }
        if (!any) {
            continue;
        }
        // Into the background: each of its pixels the coverage-weighed mean of factor x factor of the patch's.
        const int background_pixels = inner / factor;
        for (int by = 0; by < background_pixels; ++by) {
            for (int bx = 0; bx < background_pixels; ++bx) {
                float color[3] = {0.0f, 0.0f, 0.0f};
                float alpha = 0.0f;
                for (int y = 0; y < factor; ++y) {
                    for (int x = 0; x < factor; ++x) {
                        const std::uint8_t* p = pixels.data() + (static_cast<size_t>(info.margin + by * factor + y) * static_cast<size_t>(side) +
                                                                  static_cast<size_t>(info.margin + bx * factor + x)) * 4;
                        const float a = static_cast<float>(p[3]);
                        for (int c = 0; c < 3; ++c) {
                            color[c] += static_cast<float>(p[c]) * a;
                        }
                        alpha += a;
                    }
                }
                const int gx = patch.x * background_pixels + bx;
                const int gy = patch.z * background_pixels + by;
                std::uint8_t* to = background.data() + (static_cast<size_t>(gy) * static_cast<size_t>(background_width) + static_cast<size_t>(gx)) * 4;
                for (int c = 0; c < 3; ++c) {
                    to[c] = static_cast<std::uint8_t>(alpha > 0.0f ? std::lround(color[c] / alpha) : 0);
                }
                to[3] = static_cast<std::uint8_t>(std::lround(alpha / static_cast<float>(factor * factor)));
            }
        }
        const CompressedImage layer = EncodeLayer(pixels, side, info.levels);
        if (!SaveLayer(folder / GetLandColorPatchFile(level.world, patch), layer, counted.bytes_written)) {
            error = "cannot write " + (folder / GetLandColorPatchFile(level.world, patch)).string();
            return false;
        }
        info.has_patch[static_cast<size_t>(patch.z) * static_cast<size_t>(info.patches_x) + static_cast<size_t>(patch.x)] = 1;
        ++counted.patches;
        counted.peak_bytes = std::max(counted.peak_bytes, cache.GetBytes() + layer_bytes * 2 + background.size());
    }
    // The background's tiles, each with its rim of its neighbors' pixels (clamped at the land's edge).
    for (int tz = 0; tz < info.background_tiles_z; ++tz) {
        for (int tx = 0; tx < info.background_tiles_x; ++tx) {
            for (int y = 0; y < side; ++y) {
                for (int x = 0; x < side; ++x) {
                    const int gx = std::clamp(tx * inner + x - info.margin, 0, background_width - 1);
                    const int gy = std::clamp(tz * inner + y - info.margin, 0, background_height - 1);
                    std::memcpy(pixels.data() + (static_cast<size_t>(y) * static_cast<size_t>(side) + static_cast<size_t>(x)) * 4,
                                background.data() + (static_cast<size_t>(gy) * static_cast<size_t>(background_width) + static_cast<size_t>(gx)) * 4, 4);
                }
            }
            const int tile = tz * info.background_tiles_x + tx;
            if (!SaveLayer(folder / GetLandColorBackgroundFile(level.world, tile), EncodeLayer(pixels, side, info.levels), counted.bytes_written)) {
                error = "cannot write " + (folder / GetLandColorBackgroundFile(level.world, tile)).string();
                return false;
            }
        }
    }
    // The info last: a cook stopped halfway leaves no color that seems whole.
    const std::vector<std::uint8_t> info_bytes = WriteLandColorInfo(info);
    if (!WriteFile(info_path, info_bytes)) {
        error = "cannot write " + info_path.string();
        return false;
    }
    counted.bytes_written += info_bytes.size();
    counted.pictures_read = cache.loads;
    counted.peak_bytes = std::max(counted.peak_bytes, cache.peak + layer_bytes * 2 + background.size());
    counted.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    if (stats != nullptr) {
        *stats = counted;
    }
    cooked = true;
    return true;
}

} // namespace poligon
