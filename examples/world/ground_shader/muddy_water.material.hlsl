// The game's water for example_ground_shader: the engine's water (WaterSurface, DefaultWater) in a
// muddy color of its own, with foam where it is shallow at the shore.
#define MATERIAL_PATHS MATERIAL_PATH_WATER
#define MATERIAL_HAS_SURFACE
#define MATERIAL_HAS_WATER
#define MATERIAL_HAS_PARAMETERS

struct MaterialParameters {
    float3 mud;          // the color of the light the water scatters back
    float foam_depth;    // meters of water under which foam starts
};
static const MaterialParameters kMaterialDefaults = {float3(0.09, 0.07, 0.03), 0.25};

#include "poligon/material.hlsli"

MaterialSurface Surface(SurfaceInput input) {
    MaterialSurface surface = WaterSurface(input);
    surface.base_color = material.mud;
    return surface;
}

float3 Water(MaterialSurface surface, WaterInput water) {
    float3 color = DefaultWater(surface, water);
    // Foam: broken up by the waves, lit by the sky and the sun.
    float foam = saturate(1.0 - water.depth / material.foam_depth) * saturate(0.5 + 6.0 * (surface.normal.x + surface.normal.z));
    return lerp(color, WaterLightInWater(water) * 0.8, foam);
}
