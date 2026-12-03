#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "poligon/core/math.h"
#include "poligon/world/height_map.h"
#include "poligon/world/level.h"
#include "poligon/world/terrain_generator.h"

namespace poligon {

// Land from a height map made elsewhere, with named maps from pictures and water from a mask or from
// shapes: the engine's general import (as "Import heightmap" of well-known engines). It gives what
// every source of land gives, TerrainMaps (heights, named maps, water), which is cut into patches and
// cooked as generated land is (CookLevelWorld, poligon/world/land.h). A level asks for it by "land
// heights" (LevelLandHeights, poligon/world/level.h). Tool side (poligon_world_build): a released
// game reads only the cooked patches. Data of particular services (Geoportal, BDOT10k) is turned into
// these plain files by the game's own scripts.

// How a height file's numbers become meters.
struct HeightFileSettings {
    float spacing = 1.0f;  // meters between points (not in the files)
    float scale = 1.0f;    // meters per unit: a whole number of a PNG or 16-bit raw file, or a float
    float offset = 0.0f;   // meters added
    // A raw file holds no size: its points along x and z, and "u16" or "f32" (lowest byte first).
    // 0: a square, from the file's length.
    int raw_width = 0;
    int raw_depth = 0;
    std::string raw_format = "u16";
};

// Reads heights from a PNG (16- or 8-bit, its first channel), a TIFF (LoadTiffSamples: one channel,
// uncompressed, 8- or 16-bit unsigned or 32-bit float) or a raw file (any other ending: .raw, .r16,
// .r32): height = value * scale + offset. Row 0 is the land's first edge (z = 0, the north).
bool ImportHeightMap(const std::string& path, const HeightFileSettings& settings, HeightMap& map, std::string& error);

// A picture's brightness from 0 to 1 (its first channel, 8 or 16 bits: PNG, or any picture stb_image
// reads) stretched over a grid of `width` x `depth` points: corner on corner, blended between pixels.
bool ImportMaskPicture(const std::string& path, int width, int depth, std::vector<float>& values, std::string& error);

// Water as shapes, in a text file of its own:
//
//     poligon-water 1
//     water               # a body of water: its level is the lowest ground on its shore
//     point 120 340       # its outline, meters on the map (x, z from the land's first point)
//     point 180 330
//     point 160 400
//     water 212.5         # one with its level given, in meters
//     point ...
//
// A shape has at least three points; points inside it (even-odd rule) are water.
struct WaterShape {
    bool has_level = false;
    float level = 0.0f;
    std::vector<glm::vec2> points;
};
bool ParseWaterShapes(const std::string& text, std::vector<WaterShape>& shapes, std::string& error);
bool LoadWaterShapes(const std::string& path, std::vector<WaterShape>& shapes, std::string& error);

// How water is laid into the land (AddWater).
struct WaterSettings {
    float depth = 2.0f;  // meters the ground is dug under the water, in the middle
    float shore = 6.0f;  // meters from the shore over which it deepens to that
};

// Puts water into `maps` (its height map and map grid set, as LoadLevelLandHeights makes them):
// `water` says per height point whether it is water (1) or not (0); `levels`, empty or one per height
// point, a level given there (NaN where none). Each joined piece of water (four neighbors) is a lake:
// its level is the lowest given level in it, else the lowest ground on its shore; the ground under it
// is dug down by up to `depth`, deepening over `shore` from its edge, and never raised. Fills
// water_level (reaching one map point past the shore, as the generator's), water_distance and lakes.
void AddWater(TerrainMaps& maps, const std::vector<std::uint8_t>& water, const std::vector<float>& levels, const WaterSettings& settings);

// The whole land of a level's "land heights" lines: flat land of land.size, or heights from
// land.heights; every land.map as a named map; water from land.water_mask and land.water. Files are
// relative to Level::folder. The map grid is land.map_spacing apart over the whole land.
bool LoadLevelLandHeights(const Level& level, TerrainMaps& maps, std::string& error);

} // namespace poligon
