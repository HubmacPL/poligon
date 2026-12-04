#pragma once

#include <map>
#include <string>
#include <vector>

#include "poligon/core/math.h"
#include "poligon/render/renderer.h"
#include "poligon/world/terrain_generator.h"

namespace poligon {

// A level: everything about a place that is data, not code, in one text file in the style
// of the render settings file. Plants placed by rules are described in the same file
// (poligon/world/plant_rules.h).
//
//     poligon-level 1
//
//     # Where the land comes from: "land heights" (a height map: flat, or from a file, with masks
//     # and water; LevelLandHeights) or "land generator" (the terrain generator, its settings by
//     # name as "terrain.NAME"). A level without the line, as every level before 2026-12-03, has
//     # the generator's land.
//     land heights
//     land.size 1024                    # flat land: meters along x and z (one number: a square)
//     land.heights terrain/heights.png  # or heights from a file, relative to this one
//     land.map forest masks/forest.png  # a named map from a mask
//
//     # The generator's settings, when the land is generated.
//     terrain.seed 1
//     terrain.size 6000
//
//     # The look: a render settings file, relative to this one.
//     render_settings forest_render_settings.txt
//
//     # A streamed world (poligon/world/streaming.h): the cooked land's name, and how it is
//     # cut. Without "world" the land is generated and held whole.
//     world worlds/forest
//     world.patch_size 512
//     world.background_spacing 64
//     # Where the land's first point (its corner with the smallest x and z) is in the world; 0 0 0 when left
//     # out. Half the size below zero in x and z puts the land's middle at 0 0.
//     world.origin -512 0 -512
//
//     # What was painted on the land (poligon/world/land_strokes.h), relative to this file.
//     strokes forest.strokes
//
//     # The water's look: WaterMaterial by name (poligon/world/water.h).
//     water.wave_strength 0.15
//
//     # Where the player starts: "lake" (on a slope above the largest lake, looking at it)
//     # or world x, z in meters and the direction to look in degrees.
//     player_start lake
//
//     # Things put by hand: asset name, world x, z, turn in degrees, scale.
//     object rocks/boulder 3540 5120 30 1.5
//
// Unknown words, wrong numbers of values and bad numbers are errors that name the line.

// Where a level's land comes from (Level::land_source).
enum class LevelLandSource {
    Generator,  // the terrain generator with Level::terrain
    Heights,    // a height map with masks and water: Level::land
};

// A picture of the land's color covering a rectangle of the land (LevelLandHeights::color_tiles): meters
// from the land's first point, x0 z0 its corner with the smallest x and z, x1 z1 the opposite one; the
// picture's first row along z0, edge to edge (each pixel an area, as an aerial photograph's).
struct LevelLandColorTile {
    std::string file;  // relative to the level file: PNG (8-bit, gray, RGB or RGBA) or TIFF (uncompressed, 8-bit RGB or RGBA)
    float x0 = 0.0f;
    float z0 = 0.0f;
    float x1 = 0.0f;
    float z1 = 0.0f;
};

// A named map of the land from a picture (LevelLandHeights::maps).
struct LevelLandMask {
    std::string name;  // what rules ask for ("map forest 0.5 1 0.1")
    std::string file;  // relative to the level file
};

// Land from a height map, the simplest kind ("land heights"): flat, or read from a file, with named
// maps from pictures and water from a mask or from shapes. Everything is read and made by the tool
// side when the world is cooked (poligon/world/land_import.h); the game reads only the cooked patches.
//
//     land heights
//     land.size 2048 1024           # flat land: meters along x and z (one number: a square)
//     land.height 0                 # flat land's height
//     land.spacing 1                # meters between height points
//     land.map_spacing 2            # meters between map points (named maps, water)
//     land.heights h.png            # heights from a file instead: 16- or 8-bit PNG, TIFF (one channel,
//                                   #   uncompressed, 8- or 16-bit or 32-bit float), or raw
//     land.scale 0.01               # meters per unit of the file (PNG and 16-bit raw: their whole numbers)
//     land.offset 200               # meters added to every height
//     land.raw 4097 4097 u16        # a raw file: points along x and z and the format (u16 or f32,
//                                   #   lowest byte first)
//     land.map forest forest.png    # a named map: the picture's brightness, 0 to 1, over the whole land
//     land.water_mask water.png     # water where the picture is brighter than half
//     land.water lakes.txt          # water from shapes ("poligon-water 1", land_import.h)
//     land.water_depth 2            # meters the ground is dug down under water
//     land.water_shore 6            # meters from the shore over which it deepens
//     land.water_bed natural        # the bed of lakes that say nothing of it: dish (the default, a flat
//                                   #   bottom water_shore from the shore), natural (deepest in the middle) or
//                                   #   channel (the bank's slope going on under the water)
//     land.water_bank 0.3           # meters the banks of water that says nothing of it stand above it (0)
//     land.water_bank_slope 2       # meters across per meter down from its banks to the water (2)
//     land.color photo.png          # the land's color: one picture over the whole land (poligon/world/land_color.h)
//     land.color_tile a.png 0 0 4000 4000   # or pictures over rectangles of it, meters (as many as needed);
//                                   #   where none covers the land, its layers alone show
//     land.color_spacing 0.5        # meters a pixel of the color the land is cooked with (1)
//     land.color_background 16      # meters a pixel of the coarse color seen beyond the patches (16)
//
// The color lines belong to a generated land as well.
//
// A picture is stretched over the whole land, its first row along the land's first edge (the north,
// z = 0).
struct LevelLandHeights {
    float size_x = 1024.0f;
    float size_z = 1024.0f;
    float height = 0.0f;
    float spacing = 1.0f;
    float map_spacing = 2.0f;
    std::string heights;
    float scale = 1.0f;
    float offset = 0.0f;
    int raw_width = 0;
    int raw_depth = 0;
    std::string raw_format = "u16";
    std::vector<LevelLandMask> maps;
    std::string water_mask;
    std::string water;
    float water_depth = 2.0f;
    float water_shore = 6.0f;
    std::string water_bed = "dish";  // "dish" or "natural" (WaterBed, land_import.h)
    float water_bank = 0.0f;
    float water_bank_slope = 2.0f;
    // The land's color (land_color.h): one picture over the whole land, and pictures over rectangles.
    std::string color;
    std::vector<LevelLandColorTile> color_tiles;
    float color_spacing = 1.0f;
    float color_background = 16.0f;
};

struct LevelObject {
    std::string asset;
    glm::dvec2 position{0.0};  // x and z in the world
    float turn_degrees = 0.0f;
    float scale = 1.0f;
};

struct Level {
    // Where the land comes from; the generator for a level without the line "land".
    LevelLandSource land_source = LevelLandSource::Generator;
    LevelLandHeights land;
    TerrainGeneratorSettings terrain;
    // Relative to the level file; empty = the game's own look.
    std::string render_settings;
    // The cooked streamed world (poligon/world/land.h: CookLevelWorld, LandFromFiles); empty
    // = the land is generated and held whole.
    std::string world;
    // The navigation mesh's file (poligon/world/navigation.h), relative to the level file; empty = none.
    std::string nav_mesh;
    // The file of the land's strokes, relative to the level file; empty = none.
    std::string strokes;
    double world_patch_size = 512.0;
    float world_background_spacing = 64.0f;
    glm::dvec3 world_origin{0.0};  // where the map's first point is in the world
    // true: above the largest lake (FindLakeViewpoint); false: start_position and start_turn.
    bool start_at_lake = true;
    glm::dvec2 start_position{0.0};
    float start_turn_degrees = 0.0f;
    std::vector<LevelObject> objects;
    // The lakes' look; only what differs from the defaults is written to the file.
    WaterMaterial water;
    // Lines this file did not understand by itself, for parts of the engine that read the
    // same file (plant rules): each with its line number.
    std::vector<std::pair<int, std::string>> other_lines;
    // The folder of the file it was read from (LoadLevel sets it; not written): files the land names are
    // relative to it. Empty: relative to the current folder.
    std::string folder;
    // A file the level names, as a path to open.
    std::string GetPath(const std::string& relative) const;
    // Text files the level names (its strokes, land.water) held here instead of on disk, by the name the
    // level gives them: an editor's changes not saved yet, which its land is cooked with. Not written.
    std::map<std::string, std::string> held_files;
    // The text of a file the level names: held, else read from GetPath(name). False when there is none.
    bool ReadText(const std::string& name, std::string& text) const;
};

// One "land.NAME" setting from its values, as a level file's line gives them ("size" {"2048", "1024"},
// "map" {"forest", "forest.png"}); for windows and commands also "map NAME" alone (takes that map away)
// and a file setting with no value (takes the file away). False and `error` for a wrong value.
bool SetLevelLandSetting(LevelLandHeights& land, const std::string& name, const std::vector<std::string>& values, std::string& error);
// Every setting as name and text in a fixed order, a map as "map NAME" and its picture; files and the raw
// size empty when not given.
std::vector<std::pair<std::string, std::string>> GetLevelLandSettings(const LevelLandHeights& land);

// other_line_prefixes: first words of lines that other readers take (kept in other_lines
// instead of being errors), for example {"plant", "rule"}.
bool LoadLevel(const char* path, Level& level, std::string& error, const std::vector<std::string>& other_line_prefixes = {});
bool ParseLevel(const std::string& text, Level& level, std::string& error, const std::vector<std::string>& other_line_prefixes = {});
// Writes every terrain setting, the start and the objects (other_lines are written back as they were).
bool SaveLevel(const char* path, const Level& level);
// The text SaveLevel writes.
std::string WriteLevel(const Level& level);

} // namespace poligon
