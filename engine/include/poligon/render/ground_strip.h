#pragma once

#include "poligon/core/color.h"
#include "poligon/render/renderer.h"

namespace poligon {

// How a strip laid on the ground looks (Renderer::DrawGroundStrip): a road, a path, a track.
// The strip is a mesh that lies roughly on the land; what is seen is the land itself, painted:
// each pixel is lit at the point of the scene it shows, so it gets the shadows, sky light,
// ambient occlusion and fog of the ground under it, and is blended over it by its alpha.
struct GroundStripMaterial {
    // Color with alpha; alpha gives soft edges. Multiplied by `color`. Repeats along the strip.
    TextureHandle texture;
    Color color{1.0f, 1.0f, 1.0f, 1.0f};
    float metallic = 0.0f;
    float roughness = 0.9f;
    // How far, in meters, the scene may rise above the strip's surface with the strip still
    // shown there: the mesh and the drawn land never match exactly, as they are made of
    // different triangles. Anything higher hides the strip.
    float height_tolerance = 0.3f;
    // Added to height_tolerance per meter from the camera, for the coarser levels of far land.
    float tolerance_per_meter = 0.002f;
    // Surfaces turned further than this from the strip's own direction are left out, so that
    // the strip does not climb the foot of a crate or a trunk standing on it.
    float max_angle_degrees = 60.0f;
};

} // namespace poligon
