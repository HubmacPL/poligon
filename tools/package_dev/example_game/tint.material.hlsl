// The example game's material shader: the standard look with the color from a parameter.
#define MATERIAL_HAS_SURFACE
#define MATERIAL_HAS_PARAMETERS
struct MaterialParameters {
    float3 tint;
};
static const MaterialParameters kMaterialDefaults = {float3(1.0, 1.0, 1.0)};
#include "poligon/material.hlsli"

MaterialSurface Surface(SurfaceInput input) {
    MaterialSurface surface = DefaultSurface(input);
    surface.base_color = material.tint;
    return surface;
}
