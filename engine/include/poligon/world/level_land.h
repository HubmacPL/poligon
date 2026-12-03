#pragma once

#include <memory>
#include <string>
#include <vector>

#include "poligon/render/graphics_quality.h"
#include "poligon/world/land.h"
#include "poligon/world/land_strokes.h"
#include "poligon/world/level.h"
#include "poligon/world/plant_rules.h"
#include "poligon/world/terrain.h"

namespace poligon {

class AssetLibrary;
class GroundCover;
class PhysicsWorld;
class Vegetation;

// The land of a level (poligon/world/level.h): everything the level's lines say about it put
// together and streamed. The terrain with its ground layers, the lakes, the plants of the "plant"
// rules, the ground cover of the "cover" rules, what hills and crowns hide of the sky, and the
// bodies of the land and the plants. The level must name a streamed world ("world NAME"); a level
// without one has no land. It needs neither the scene nor flecs: Application and the editor use
// it, and so can a game that draws and simulates by itself.
//
//     LevelLand land;
//     LevelLandSettings settings;
//     settings.folder = "data/land";                       // cooked there when out of date
//     if (!land.Open({&renderer, &assets, &physics}, level, settings, error)) ...
//     // before every tick, with the positions of everything that moves on the land:
//     land.RequirePatches(positions);
//     // every frame, before and after Renderer::BeginFrame:
//     land.Update(camera.position, quality);
//     land.Draw(camera);
//
// The map lies in the world from Level::world_origin on: a world position less that origin is a map
// position (x, z and the height y). Everything here takes and gives world positions; strokes, plant rules and
// the land's own patches (GetLandSource) are on the map. What a kind of plant is like (levels of detail, wind, what blocks the player) comes with its
// model from the asset list ("plant_..." lines: LoadPlantSettings, poligon/world/plants.h). Kinds
// made by the engine need no model: procedural/reed, procedural/cattail, procedural/water_lily,
// procedural/short_grass, procedural/meadow_grass, procedural/flowers.

// --- The level's lines ---

// The words that begin lines of plant rules and ground layers (LoadLevel's other_line_prefixes).
const std::vector<std::string>& GetLevelLandWords();
// The ground layers and plant rules among Level::other_lines; lines with other words are left out.
bool ReadLevelLand(const Level& level, std::vector<GroundLayer>& layers, std::vector<PlantRule>& rules, std::string& error);
// Puts them back: the lines of other readers first, as they were, then the layers, then the rules.
void WriteLevelLand(Level& level, const std::vector<GroundLayer>& layers, const std::vector<PlantRule>& rules);

// Whether a land can be made from the level's settings (sizes and spacings that fit each other,
// layers and rules that read): what a person can type into a file or a window must never stop the
// program. Everything below that takes a level checks it first.
bool CheckLevelLand(const Level& level, std::string& error);

// --- Cooking ---
//
// Land is cooked by the tool side only (poligon_world_build: the editor, poligon release, asset_cooker,
// tools on poligon_engine): GenerateLevelTerrain, CookLevelLand and the cache functions below are defined
// there. A game reads the cooked world (LevelLand::Open), and says what to do when it is missing.

// Whether the level's world is cooked in `folder` with the level's settings as they are now.
bool IsLevelLandCooked(const Level& level, const std::string& folder);
// The slow part alone (minutes for 6 x 6 km): generates the land with the level's settings into
// the cache beside `folder` (named FOLDER_cache) unless it is there. Safe on any thread.
bool GenerateLevelTerrain(const Level& level, const std::string& folder, std::string& error, const std::atomic<bool>* stop = nullptr);
// The generated lands kept beside `folder` and their bytes; and deleting them but for the level's own.
std::uint64_t GetLevelLandCacheSize(const std::string& folder);
std::uint64_t ClearLevelLandCache(const Level& level, const std::string& folder);
// CookLevelWorld into `folder` with the level's ground layers. Safe on any thread, but no LevelLand
// may have the folder's world open meanwhile.
bool CookLevelLand(const Level& level, const std::string& folder, bool& cooked, std::string& error);

// --- The land ---

struct LevelLandServices {
    // Without a renderer there is only what is simulated: heights and the land's bodies, no plants.
    Renderer* renderer = nullptr;
    // Models and ground textures; also the cooked world when LevelLandSettings::folder is empty.
    AssetLibrary* assets = nullptr;
    // nullptr: no bodies (the editor).
    PhysicsWorld* physics = nullptr;
};

// What cooks a level's land when it is missing or out of date (CookLevelLand, tool side).
using LevelLandCooker = bool (*)(const Level& level, const std::string& folder, bool& cooked, std::string& error);

struct LevelLandSettings {
    // Where the cooked world is; cooked there by Open when it is missing or out of date by `cooker`
    // (unless `cook` is false). Without a cooker, or with `cook` false, a world missing or out of date
    // is an error that says how to cook it. Empty: the world is read from the assets as it is.
    std::string folder;
    bool cook = true;
    // &CookLevelLand in a program with the tool side (the editor, tools); a game has none.
    LevelLandCooker cooker = nullptr;
    // Painted over it (poligon/world/land_strokes.h: LoadLandStrokes of Level::strokes).
    LandStrokes strokes;
    // Windows in patches around the camera (radius 4 = 9 x 9), and around each position of
    // RequirePatches for bodies.
    int terrain_window = 4;
    int plant_window = 3;
    int sky_window = 2;
    int collision_window = 1;
    // Terrain detail and ground cover radius before the graphics quality's scales.
    float terrain_detail = 2.0f;
    float ground_cover_radius = 90.0f;
    // Loads everything at once in Update, so that pictures do not depend on timing (headless runs).
    bool synchronous = false;
};

struct LevelStart {
    glm::dvec3 position{0.0};  // on the ground
    float turn_degrees = 0.0f;  // FreeCamera::yaw_degrees
};

class LevelLand {
public:
    LevelLand();
    // Detaches everything: its bodies leave the physics world.
    ~LevelLand();
    LevelLand(const LevelLand&) = delete;
    LevelLand& operator=(const LevelLand&) = delete;

    // Puts the level's land together. A missing model or texture does not stop it: it is left out
    // and named in GetWarnings. Outside BeginFrame and EndFrame. Once per LevelLand.
    bool Open(const LevelLandServices& services, const Level& level, const LevelLandSettings& settings, std::string& error);
    bool IsOpen() const;
    const std::vector<std::string>& GetWarnings() const;

    // Takes new plant and cover rules and the player's start (which rules' areas lie around): plants, ground cover and crowns are made again, the land
    // itself stays. Outside BeginFrame and EndFrame. False and unchanged when the rules do not read.
    bool RebuildPlants(const Level& level, std::string& error);
    void SetWater(const WaterMaterial& water);
    // Takes other strokes: the patches they touch are computed again, the ground at once, what else is on it in
    // the background; with `plants` false (while a brush is being drawn) the plants wait for the next call.
    // Outside BeginFrame and EndFrame. The far background keeps the strokes it was opened with.
    void SetStrokes(const LandStrokes& strokes, bool plants = true);
    // Shows a held stroke while it is drawn, every frame with what came to it since: the ground alone, at once,
    // on top of the strokes there are. The next SetStrokes (with it, or without) ends that. Smoothing comes in
    // new points, the others may hold a point longer. Outside BeginFrame and EndFrame.
    void ShowLive(const LandStroke& stroke);
    // What is in the patch under a place of the map; for tests: how many patches the last SetStrokes touched.
    int GetTouchedPatchCount() const;

    // Before every tick: the bodies of the land and the plants around every position, loaded now if
    // missing and let go elsewhere. Depends on the positions only (determinism: docs/en/streaming.md).
    void RequirePatches(const std::vector<glm::dvec3>& positions);
    // Every frame, outside BeginFrame and EndFrame: what is drawn follows the camera, and the
    // quality's scales are applied when they changed.
    void Update(const glm::dvec3& camera_position, const GraphicsQuality& quality);
    // Waits until everything around the last Update's camera is loaded.
    void FinishLoading();
    // Whether patches around the last Update's camera are still being loaded (true before the first Update): a land
    // opened beside another is shown in its place once this is false.
    bool IsLoading() const;
    // Between BeginFrame and EndFrame, with that frame's camera.
    void Draw(const Camera& camera);

    const LandInfo& GetInfo() const;
    // Height of the ground at a world place, from the land's own patches (read if not held), so it
    // never depends on what has been loaded. Outside the land the nearest edge counts.
    double GetHeight(double x, double z) const;
    // Meters of water above the ground there; 0 on land.
    float GetWaterDepth(double x, double z) const;
    // Where the level's player starts.
    LevelStart GetStart() const;
    // Where a ray first meets the ground within `reach` meters: heights near the camera are the
    // land's, far ones the coarse background's. Without a renderer the land's everywhere.
    bool FindGround(const glm::dvec3& origin, const glm::vec3& direction, double reach, glm::dvec3& place) const;

    // Counts for tests and windows.
    int GetPlantCount() const;
    int GetPatchCount() const;
    int GetWaterSurfaceCount() const;

    // The parts, for a game that does more with them; nullptr without a renderer. Plants and
    // ground cover are new objects after RebuildPlants.
    Terrain* GetTerrain();
    Vegetation* GetPlants();
    GroundCover* GetGroundCover();
    LandSource* GetLandSource();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Where a thing put by hand stands on the land: the lowest ground under the middle and the corners
// of its footprint (its model's box), so that no corner hangs in the air.
double FindFootprintHeight(const LevelLand& land, const LevelObject& object, const glm::vec3& bounds_min, const glm::vec3& bounds_max);

} // namespace poligon
