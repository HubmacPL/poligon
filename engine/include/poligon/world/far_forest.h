#pragma once

#include <memory>
#include <vector>

#include "poligon/core/math.h"
#include "poligon/render/renderer.h"
#include "poligon/world/height_map.h"
#include "poligon/world/land.h"
#include "poligon/world/streaming.h"

namespace poligon {

// The far forest: where the plants' window ends, forests still stand on the land as strips of
// painted trees. Upright strips stand on the land along lines a few tens of meters apart in both
// directions (in theHunter Classic's way: "fins"), each showing a picture of a forest's edge
// (`strip_texture`: trees, transparent above them), shown where a density map over the whole
// land says forest grows. Seen from afar, on slopes and against the sky, they give the forest's
// outline and color, which the bare background land lacks.
//
//     FarForestSettings settings;
//     settings.density = forest_density;       // a map over the land, 0 = none, 1 = full
//     settings.strip_texture = strip;          // e.g. 512 x 128, trees standing on its bottom edge
//     FarForest far_forest(renderer, land.GetInfo(), settings);
//     // every frame, before BeginFrame (it may build its mesh then):
//     far_forest.Update(camera.position, streamer.GetAttached(plant_source));
//     // between BeginFrame and EndFrame:
//     far_forest.Draw(renderer);
//
// It is drawn only on patches without plants (the patches given to Update) within `radius`
// patches of the camera's, and fades in over `fade_width` meters away from the rectangle around
// the patches with plants (a dithered fade, as between levels of detail). Strips stand on
// LandInfo::background's heights, sunk `sink` meters into the ground so that the finer land of
// held patches does not show a gap under them. They are lit as ground facing up (as a canopy
// seen from afar is) and cast no shadow. All patches go out in one draw call per pass; the mesh
// is made again when the set of patches changes (the strips of each patch are kept, so making it
// is a copy). Only drawn: nothing here touches the game state. Docs: docs/en/vegetation.md, Far
// forest.
struct FarForestSettings {
    // Where forest grows and how thickly (0 to 1), over the land in map coordinates (as
    // LandInfo::background: point (0, 0) at the land's first point, `spacing` meters apart).
    // The strips' coverage is the picture's alpha times this; 0 everywhere around a strip leaves
    // it out. Empty: forest everywhere.
    HeightMap density;
    // The strips' picture: x along the strip (repeating every `texture_length` meters), y from
    // the top of the trees (0) to the ground (1); alpha = where trees are. A color texture.
    TextureHandle strip_texture;
    float texture_length = 128.0f;  // meters of strip one picture covers
    float strip_height = 24.0f;     // meters from the ground to the picture's top edge
    float strip_spacing = 64.0f;    // meters between strips (the patch size must be a multiple)
    float sink = 3.0f;              // meters the strips go below the background's heights
    int radius = 7;                 // patches around the camera's that may have strips (15 x 15)
    float fade_width = 300.0f;      // meters over which strips fade in beyond the plants' patches
    float alpha_cutoff = 0.5f;      // coverage below which a pixel of a strip is left out
    Color color{1.0f, 1.0f, 1.0f, 1.0f};  // multiplies the picture
};

struct FarForestStats {
    int patches = 0;     // patches with strips in the mesh
    int strips = 0;      // strip pieces (one between two neighboring points of a line)
    int rebuilds = 0;    // times the mesh was made, since the start
};

class FarForest {
public:
    // `info` is the land's (LandSource::GetInfo); it must outlive the far forest, as must the
    // renderer.
    FarForest(Renderer& renderer, const LandInfo& info, const FarForestSettings& settings);
    ~FarForest();
    FarForest(const FarForest&) = delete;
    FarForest& operator=(const FarForest&) = delete;

    // The camera's position and the patches that have plants now (WorldStreamer::GetAttached
    // of the plants' source). Makes the mesh again when either changes the set of patches with
    // strips or the fade. Call outside BeginFrame and EndFrame.
    void Update(const glm::dvec3& camera_position, const std::vector<PatchCoord>& patches_with_plants);
    // Draws the strips (nothing before the first Update or when no patch has strips).
    void Draw(Renderer& renderer);

    // The material the strips are drawn with (the engine's far forest material shader): for
    // changing its color or picture with Material::SetParameter or texture names.
    Material& GetMaterial();
    FarForestStats GetStats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace poligon
