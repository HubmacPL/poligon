#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "poligon/world/land_color.h"

namespace poligon {

struct Level;
struct LandInfo;

// Cooking the land's color (poligon/world/land_color.h) from the pictures a level names (land.color,
// land.color_tile, land.color_spacing, land.color_background in poligon/world/level.h). Tool side
// (poligon_world_build): a game reads the cooked files only.
//
// Each patch is cut from the pictures that cover it, `land.color_spacing` meters a pixel (a picture
// finer than that is averaged, up to 4 x 4 of its pixels into one), with a rim of kLandColorMargin
// pixels of its neighbors, its mipmaps made by coverage (no picture: alpha 0, which does not darken
// what is covered), then block-compressed (BC1, sRGB; a block mostly uncovered is left transparent).
// The background is the patches' color averaged down to `land.color_background` meters a pixel.
//
// A picture is read whole (PNG through stb_image: gray, RGB or RGBA, 8-bit; TIFF: uncompressed, in
// strips, 8-bit RGB or RGBA, as a game's script writes it), so pictures held at once must fit in
// `memory_budget`: the land is cooked patch by patch in an order that keeps near patches together (a
// Z-order curve), and the pictures used least recently are let go. A land of 32 x 32 km at half a meter
// (64000 x 64000 pixels, about 12 GB of color) is given as tiles; one picture larger than the budget is
// an error that says so.

struct LandColorCookSettings {
    std::size_t memory_budget = std::size_t{2048} << 20;  // bytes of pictures held at once
};

struct LandColorCookStats {
    double seconds = 0.0;
    std::size_t peak_bytes = 0;     // pictures held, the patch being made and the background, at most at once
    std::size_t bytes_written = 0;  // the cooked files
    int patches = 0;                // patches with color
    int pictures_read = 0;          // pictures decoded (again after being let go too)
};

// Whether a level names any picture of the land's color.
bool HasLevelColor(const Level& level);
// What a land's color is made from: its settings, each picture's name, place, size and time of change, and
// how the land is cut.
std::uint64_t HashLevelColor(const Level& level, const LandInfo& land);
// Whether `cooked_folder` holds the color of the level's world as the level names it now.
bool IsLevelColorCooked(const Level& level, const LandInfo& land, const char* cooked_folder);
// Cooks the color of the level's world into `cooked_folder` beside its patches, when it is not cooked
// already (`cooked` says whether it was). A level without color has its old color file taken away.
bool CookLandColor(const Level& level, const LandInfo& land, const char* cooked_folder, bool& cooked, std::string& error,
                   LandColorCookStats* stats = nullptr, const LandColorCookSettings& settings = LandColorCookSettings{});

} // namespace poligon
