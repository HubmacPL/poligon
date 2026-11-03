// A game's water for material_terrain_water_test: the engine's water with its own light mixed in
// (Water) and its coverage set by a parameter (Surface's alpha, which the shore fade multiplies).
#define MATERIAL_PATHS MATERIAL_PATH_WATER
#define MATERIAL_HAS_SURFACE
#define MATERIAL_HAS_WATER
#define MATERIAL_HAS_PARAMETERS

struct MaterialParameters {
    float3 paint;
    float amount;     // 0: the engine's water, 1: the paint alone
    float coverage;   // the surface's alpha
};
static const MaterialParameters kMaterialDefaults = {float3(0.0, 0.0, 1.0), 0.0, 1.0};

#include "poligon/material.hlsli"

MaterialSurface Surface(SurfaceInput input) {
    MaterialSurface surface = WaterSurface(input);
    surface.alpha = material.coverage;
    return surface;
}

float3 Water(MaterialSurface surface, WaterInput water) {
    return lerp(DefaultWater(surface, water), material.paint, material.amount);
}
