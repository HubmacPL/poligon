#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "poligon/core/texture_compression.h"
#include "poligon/world/streaming.h"

namespace poligon {

class AssetLibrary;

// The land's color: a picture laid over the land (an aerial photograph, a painted map), seen from far as
// the ground's color, near tinting the ground layers (TerrainColorMap in poligon/render/renderer.h). A
// feature of the core, game side: it reads the color the tools cooked with the land and gives it to the
// streamed terrain patch by patch. Where the picture comes from (photographs fetched and joined, their
// colors matched) is a game's script; the level names the pictures (land.color, land.color_tile in
// poligon/world/level.h) and the tools cut and compress them (CookLandColor, poligon/world/land_color_build.h).
//
// Cooked, beside the world's own files (poligon/world/land.h):
// - NAME.pcolor: what the color is (LandColorInfo);
// - NAME/X_Z.pcolor: a patch's color, only for patches a picture covers: a square of
//   patch_size / spacing pixels and a rim of at least kLandColorMargin pixels of its neighbors' color around
//   it (wider, so that the layer's side is a multiple of 64: a patch of 1024 pixels gets 32 on each side),
//   with its mipmaps down to a sixteenth (each a multiple of 4, as block-compressed copies need),
//   block-compressed (BC1, sRGB), alpha 0 where no picture covers the land;
// - NAME/background_I.pcolor: the whole land's color, background_spacing meters a pixel, cut into tiles
//   of the same size as a patch's (row by row, first along x).
// Files of a texture as the asset cooker writes them (SaveCompressedImage).

// Pixels of a patch's neighbors kept around it at least, so that filtering at its edge reads them and no
// seam shows.
constexpr int kLandColorMargin = 8;
// A patch's layer for `inner` pixels of the patch: its side (a multiple of 64) and its rim.
int GetLandColorLayerPixels(int inner);

struct LandColorInfo {
    // What it was cooked from (HashLevelColor, land_color_build.h): cooked again when it changes.
    std::uint64_t settings_hash = 0;
    int patches_x = 0;
    int patches_z = 0;
    double patch_size = 0.0;
    float spacing = 1.0f;  // meters a pixel of a patch's color
    int margin = kLandColorMargin;
    int layer_pixels = 0;  // a layer's side: patch_size / spacing + 2 margin (GetLandColorLayerPixels)
    int levels = 0;        // mipmap levels of every layer
    // Per patch, row by row: 1 = it has a file of its color.
    std::vector<std::uint8_t> has_patch;
    float background_spacing = 16.0f;
    int background_tiles_x = 0;
    int background_tiles_z = 0;

    bool HasPatch(PatchCoord patch) const;
};

std::string GetLandColorInfoFile(const std::string& world_name);                       // "NAME.pcolor"
std::string GetLandColorPatchFile(const std::string& world_name, PatchCoord patch);   // "NAME/X_Z.pcolor"
std::string GetLandColorBackgroundFile(const std::string& world_name, int tile);      // "NAME/background_I.pcolor"

// The info file's bytes, and back. False (and `error`) for a file that is not one or is cut short.
std::vector<std::uint8_t> WriteLandColorInfo(const LandColorInfo& info);
bool ReadLandColorInfo(const std::vector<std::uint8_t>& bytes, LandColorInfo& info, std::string& error);

// A cooked land's color, read through an asset library (the cooked folder or an archive) from any thread.
class LandColorFiles {
public:
    // False with an empty `error` when the world has no color; false with a reason when its file is broken.
    bool Open(const AssetLibrary& library, const std::string& world_name, std::string& error);
    bool IsOpen() const { return library_ != nullptr; }
    const LandColorInfo& GetInfo() const { return info_; }
    // A patch's color; false with an empty `error` where the picture covers nothing of the patch.
    bool ReadPatch(PatchCoord patch, CompressedImage& image, std::string& error) const;
    // The background's tiles, row by row.
    bool ReadBackground(std::vector<CompressedImage>& tiles, std::string& error) const;

private:
    const AssetLibrary* library_ = nullptr;
    std::string name_;
    LandColorInfo info_;
};

} // namespace poligon
