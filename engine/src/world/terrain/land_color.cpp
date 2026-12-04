// The land's color as it was cooked (poligon/world/land_color.h). Game side.
#include "poligon/world/land_color.h"

#include <cstring>

#include "poligon/assets/assets.h"
#include "poligon/core/binary_io.h"

namespace poligon {

namespace {

constexpr const char* kColorInfoHeader = "poligon-color 1\n";

} // namespace

int GetLandColorLayerPixels(int inner) {
    return (inner + 2 * kLandColorMargin + 63) / 64 * 64;
}

bool LandColorInfo::HasPatch(PatchCoord patch) const {
    if (patch.x < 0 || patch.z < 0 || patch.x >= patches_x || patch.z >= patches_z) {
        return false;
    }
    const size_t index = static_cast<size_t>(patch.z) * static_cast<size_t>(patches_x) + static_cast<size_t>(patch.x);
    return index < has_patch.size() && has_patch[index] != 0;
}

std::string GetLandColorInfoFile(const std::string& world_name) {
    return world_name + ".pcolor";
}

std::string GetLandColorPatchFile(const std::string& world_name, PatchCoord patch) {
    return world_name + "/" + std::to_string(patch.x) + "_" + std::to_string(patch.z) + ".pcolor";
}

std::string GetLandColorBackgroundFile(const std::string& world_name, int tile) {
    return world_name + "/background_" + std::to_string(tile) + ".pcolor";
}

std::vector<std::uint8_t> WriteLandColorInfo(const LandColorInfo& info) {
    BinaryWriter writer;
    writer.data.assign(kColorInfoHeader, kColorInfoHeader + std::strlen(kColorInfoHeader));
    writer.Raw(info.settings_hash);
    writer.Raw(info.patches_x);
    writer.Raw(info.patches_z);
    writer.Raw(info.patch_size);
    writer.Raw(info.spacing);
    writer.Raw(info.margin);
    writer.Raw(info.layer_pixels);
    writer.Raw(info.levels);
    writer.Array(info.has_patch);
    writer.Raw(info.background_spacing);
    writer.Raw(info.background_tiles_x);
    writer.Raw(info.background_tiles_z);
    return writer.data;
}

bool ReadLandColorInfo(const std::vector<std::uint8_t>& bytes, LandColorInfo& info, std::string& error) {
    info = LandColorInfo{};
    BinaryReader reader(bytes.data(), bytes.size());
    if (!reader.Header(kColorInfoHeader) || !reader.Raw(info.settings_hash) || !reader.Raw(info.patches_x) || !reader.Raw(info.patches_z) ||
        !reader.Raw(info.patch_size) || !reader.Raw(info.spacing) || !reader.Raw(info.margin) || !reader.Raw(info.layer_pixels) || !reader.Raw(info.levels) ||
        !reader.Array(info.has_patch) || !reader.Raw(info.background_spacing) || !reader.Raw(info.background_tiles_x) || !reader.Raw(info.background_tiles_z)) {
        error = "not a land's color file (\"poligon-color 1\"), or cut short";
        return false;
    }
    if (info.patches_x < 1 || info.patches_z < 1 || info.has_patch.size() != static_cast<size_t>(info.patches_x) * static_cast<size_t>(info.patches_z) ||
        info.layer_pixels < 4 || info.layer_pixels % 4 != 0 || info.margin < 0 || 2 * info.margin >= info.layer_pixels || info.levels < 1 ||
        info.background_tiles_x < 1 || info.background_tiles_z < 1) {
        error = "a land's color file with impossible sizes";
        return false;
    }
    return true;
}

bool LandColorFiles::Open(const AssetLibrary& library, const std::string& world_name, std::string& error) {
    library_ = nullptr;
    error.clear();
    std::vector<std::uint8_t> bytes;
    if (!library.ReadFile(GetLandColorInfoFile(world_name), bytes)) {
        return false;  // no color
    }
    if (!ReadLandColorInfo(bytes, info_, error)) {
        error = GetLandColorInfoFile(world_name) + ": " + error;
        return false;
    }
    library_ = &library;
    name_ = world_name;
    return true;
}

bool LandColorFiles::ReadPatch(PatchCoord patch, CompressedImage& image, std::string& error) const {
    error.clear();
    if (library_ == nullptr || !info_.HasPatch(patch)) {
        return false;
    }
    std::vector<std::uint8_t> bytes;
    const std::string file = GetLandColorPatchFile(name_, patch);
    if (!library_->ReadFile(file, bytes)) {
        error = "cannot read " + file;
        return false;
    }
    if (!LoadCompressedImageFromMemory(bytes.data(), bytes.size(), image, error) || image.width != info_.layer_pixels ||
        image.height != info_.layer_pixels || static_cast<int>(image.levels.size()) != info_.levels || image.format != TextureFormat::Bc1) {
        error = file + ": " + (error.empty() ? std::string("not a layer of the land's color") : error);
        return false;
    }
    return true;
}

bool LandColorFiles::ReadBackground(std::vector<CompressedImage>& tiles, std::string& error) const {
    tiles.clear();
    error.clear();
    if (library_ == nullptr) {
        return false;
    }
    for (int tile = 0; tile < info_.background_tiles_x * info_.background_tiles_z; ++tile) {
        std::vector<std::uint8_t> bytes;
        const std::string file = GetLandColorBackgroundFile(name_, tile);
        CompressedImage image;
        if (!library_->ReadFile(file, bytes) || !LoadCompressedImageFromMemory(bytes.data(), bytes.size(), image, error) ||
            image.width != info_.layer_pixels || image.height != info_.layer_pixels || static_cast<int>(image.levels.size()) != info_.levels) {
            error = file + ": " + (error.empty() ? std::string("missing, or not a layer of the land's color") : error);
            tiles.clear();
            return false;
        }
        tiles.push_back(std::move(image));
    }
    return true;
}

} // namespace poligon
