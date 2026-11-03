// The game's ground for example_ground_shader: the engine's terrain (TerrainSurface), darker and
// glossier near the water's level, as wet soil is, fading out over a band above it.
#define MATERIAL_PATHS MATERIAL_PATH_TERRAIN
#define MATERIAL_HAS_SURFACE
#define MATERIAL_HAS_PARAMETERS

struct MaterialParameters {
    float water_level;  // world height of the water, meters
    float wet_band;     // how far above it the ground is still wet
};
static const MaterialParameters kMaterialDefaults = {0.0, 0.6};

#include "poligon/material.hlsli"

MaterialSurface Surface(SurfaceInput input) {
    MaterialSurface surface = TerrainSurface(input);
    float wet = 1.0 - saturate((input.absolute_position.y - material.water_level) / material.wet_band);
    surface.base_color *= lerp(1.0, 0.45, wet);
    surface.roughness = lerp(surface.roughness, 0.25, wet);
    return surface;
}
