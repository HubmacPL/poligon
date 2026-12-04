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
//     bed natural         #   dish, natural or channel (WaterBed)
//     bank 0.3          # its banks stand 0.3 m above its water (from its shore or banks): the level is that much lower
//     bank_slope 8      #   and the ground beside it comes down to the water 1 in 8 (meters across per meter down)
//     point ...
//     river               # a river: its axis from the source to the mouth (at least two points)
//     point 40 900 6      #   x, z and the width of its water there, in meters
//     level 212           #   the level of its water at the point before, when it is given
//     point 300 760 9
//     ...                 #   depth, shore and bed as a lake's
//
// A lake has at least three points; points inside it (even-odd rule) are water. A river's axis is a smooth curve
// through its points (RiverCurvePoint), its width goes smoothly from point to point along it; its level, where not
// given, comes from its banks (AddWater, poligon/world/land_import.h).

// What a block of the file is.
enum class WaterKind { Lake, River };

// How far a river's banks may be lowered beside its water (meters past its half width), at most: a bank of 1 in 2
// down to its level.
constexpr float kRiverBankReach = 60.0f;

// The shape of a lake's bed (AddWater).
enum class WaterBed {
    Default,  // the land's (land.water_bed)
    Dish,     // dug `depth` down, deepening over `shore` from the edge: a flat bottom (as before 2026-12-03)
    Natural,  // deepest in the middle, gentle and smooth: a shallow shelf `shore` wide, then down to the middle
    Channel,  // a river's channel: its bank's slope (bank_slope) goes on under the water down to `depth`, flat below
};
const char* GetWaterBedName(WaterBed bed);  // "default", "dish", "natural", "channel"
bool FindWaterBed(const std::string& name, WaterBed& bed);

struct WaterShape {
    WaterKind kind = WaterKind::Lake;
    bool has_level = false;
    float level = 0.0f;
    bool has_depth = false;
    float depth = 0.0f;
    bool has_shore = false;
    float shore = 0.0f;
    bool has_bank = false;
    float bank = 0.0f;        // meters its banks stand above its water
    bool has_bank_slope = false;
    float bank_slope = 0.0f;  // meters across per meter down to the water
    WaterBed bed = WaterBed::Default;
    std::vector<glm::vec2> points;
    // A river's, one per point: the width of its water, and its level when given (NaN where not).
    std::vector<float> widths;
    std::vector<float> levels;
};
bool ParseWaterShapes(const std::string& text, std::vector<WaterShape>& shapes, std::string& error);
bool LoadWaterShapes(const std::string& path, std::vector<WaterShape>& shapes, std::string& error);
// The file's text, as ParseWaterShapes reads it back to the bit (numbers as short as read back exactly).
std::string WriteWaterShapes(const std::vector<WaterShape>& shapes);
// The area inside a lake's outline, or along a river's axis times its width, square meters.
float GetWaterShapeArea(const WaterShape& shape);

// A point of a river's axis: the smooth curve through its points (centripetal Catmull-Rom: through every point,
// without loops or overshoot), `t` from 0 to 1 between point `segment` and the next.
glm::vec2 RiverCurvePoint(const std::vector<glm::vec2>& points, size_t segment, float t);

// The strokes that change heights where they can change the water: those that reach within `margin` meters of a
// shape's outline (its rectangle), or of a stroke found before them (a bay dug by one is water too). With a water
// mask every one that changes heights. Cooking, the cooked land's description and the editor all go by these, so
// painting far from the water does not make the land out of date.
LandStrokes FindWaterStrokes(const std::vector<WaterShape>& shapes, bool has_mask, const LandStrokes& strokes, float margin = 2.0f);

} // namespace poligon
