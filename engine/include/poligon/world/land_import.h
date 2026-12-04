#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "poligon/core/math.h"
#include "poligon/world/height_map.h"
#include "poligon/world/land_strokes.h"
#include "poligon/world/level.h"
#include "poligon/world/terrain_generator.h"
#include "poligon/world/water_shapes.h"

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

// Water as shapes, in a text file of its own: WaterShape and its file, poligon/world/water_shapes.h.

// How water is laid into the land (AddWater).
struct WaterSettings {
    float depth = 2.0f;  // meters the ground is dug under the water, in the middle
    float shore = 6.0f;  // meters from the shore over which it deepens to that (Dish), or its shallow shelf (Natural)
    WaterBed bed = WaterBed::Dish;
    float bank = 0.0f;         // meters its banks stand above its water: its level that much under its shore or banks
    float bank_slope = 2.0f;   // meters across per meter down from its banks to its water
};

// A river as AddWater takes it: its axis from the source, the width of its water and its level where given (NaN where
// not), one per point; its bed.
struct RiverInput {
    std::vector<glm::vec2> points;
    std::vector<float> widths;
    std::vector<float> levels;
    WaterSettings settings;
};

// Everything AddWater takes. Per height point: `water` (1: water), `levels` (empty, or a level given
// there, NaN where none), `shapes` (empty, or the shape a point lies in, -1 for none: the piece of
// water takes the settings of its first shape, `shape_settings`, else `settings`).
struct WaterInput {
    std::vector<std::uint8_t> water;
    std::vector<float> levels;
    WaterSettings settings;
    std::vector<int> shapes;
    std::vector<WaterSettings> shape_settings;
    // Each shape's outline (a lake's; empty for a river), from which a lake with a bank is measured.
    std::vector<std::vector<glm::vec2>> shape_points;
    // Painted over the land (poligon/world/land_strokes.h): their heights are what the water lies on. Water
    // fills what is lower than its level next to it (a bay dug beside a lake) and leaves what rises above
    // it (an island). The heights of `maps` stay without them (the land puts them on when it is read).
    LandStrokes strokes;
    // Rivers, laid after the lakes (they may end in them).
    std::vector<RiverInput> rivers;
};

// Puts water into `maps` (its height map and map grid set, as LoadLevelLandHeights makes them):
// `water` says per height point whether it is water (1) or not (0); `levels`, empty or one per height
// point, a level given there (NaN where none). Each joined piece of water (four neighbors) is a lake:
// its level is the lowest given level in it, else the lowest ground on its shore; the ground under it
// is dug down by up to `depth` (WaterBed: a dish or a natural bed), and never raised. Then the water is
// everything lower than the lake's level joined to it, on the land with the strokes over it. Fills
// water_level (reaching one map point past the shore, as the generator's), water_distance and lakes.
void AddWater(TerrainMaps& maps, const WaterInput& input);
// The same without shapes and strokes.
void AddWater(TerrainMaps& maps, const std::vector<std::uint8_t>& water, const std::vector<float>& levels, const WaterSettings& settings);

// The whole land of a level's "land heights" lines: flat land of land.size, or heights from
// land.heights; every land.map as a named map; water from land.water_mask and land.water, lying on the
// land with the level's height strokes (Level::strokes) when it has water. Files are relative to
// Level::folder; the strokes and the shapes are read by Level::ReadText (held by an editor, or the files).
// The map grid is land.map_spacing apart over the whole land.
bool LoadLevelLandHeights(const Level& level, TerrainMaps& maps, std::string& error);

} // namespace poligon
