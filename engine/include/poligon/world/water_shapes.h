#pragma once

#include <string>
#include <vector>

#include "poligon/core/math.h"
#include "poligon/world/land_strokes.h"

namespace poligon {

// Lakes of a land from heights as shapes in a text file of their own (land.water of a level, poligon/world/level.h).
// Game side: what the cooked land was made from is checked against them (HashLevelWorld); the tool side lays them
// into the land (AddWater, poligon/world/land_import.h).

// Water as shapes, in a text file of its own:
//
//     poligon-water 1
//     water               # a body of water: its level is the lowest ground on its shore
//     point 120 340       # its outline, meters on the map (x, z from the land's first point)
//     point 180 330
//     point 160 400
//     water 212.5         # one with its level given, in meters
//     depth 6             # its own bed (each line may be left out: the land's, land.water_*):
//     shore 20            #   meters in the middle, meters of shore
//     bed natural         #   dish or natural (WaterBed)
//     point ...
//
// A shape has at least three points; points inside it (even-odd rule) are water.

// The shape of a lake's bed (AddWater).
enum class WaterBed {
    Default,  // the land's (land.water_bed)
    Dish,     // dug `depth` down, deepening over `shore` from the edge: a flat bottom (as before 2026-12-03)
    Natural,  // deepest in the middle, gentle and smooth: a shallow shelf `shore` wide, then down to the middle
};
const char* GetWaterBedName(WaterBed bed);  // "default", "dish", "natural"
bool FindWaterBed(const std::string& name, WaterBed& bed);

struct WaterShape {
    bool has_level = false;
    float level = 0.0f;
    bool has_depth = false;
    float depth = 0.0f;
    bool has_shore = false;
    float shore = 0.0f;
    WaterBed bed = WaterBed::Default;
    std::vector<glm::vec2> points;
};
bool ParseWaterShapes(const std::string& text, std::vector<WaterShape>& shapes, std::string& error);
bool LoadWaterShapes(const std::string& path, std::vector<WaterShape>& shapes, std::string& error);
// The file's text, as ParseWaterShapes reads it back to the bit (numbers as short as read back exactly).
std::string WriteWaterShapes(const std::vector<WaterShape>& shapes);
// The area inside a shape's outline, square meters.
float GetWaterShapeArea(const WaterShape& shape);

// The strokes that change heights where they can change the water: those that reach within `margin` meters of a
// shape's outline (its rectangle), or of a stroke found before them (a bay dug by one is water too). With a water
// mask every one that changes heights. Cooking, the cooked land's description and the editor all go by these, so
// painting far from the water does not make the land out of date.
LandStrokes FindWaterStrokes(const std::vector<WaterShape>& shapes, bool has_mask, const LandStrokes& strokes, float margin = 2.0f);

} // namespace poligon
