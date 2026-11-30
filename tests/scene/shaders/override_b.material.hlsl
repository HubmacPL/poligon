// A shader that is one color, whatever the light (material_override_test).
#define MATERIAL_PATHS MATERIAL_PATH_MESH
#define MATERIAL_HAS_SURFACE
#define MATERIAL_HAS_PARAMETERS
struct MaterialParameters {
    float3 paint;
};
static const MaterialParameters kMaterialDefaults = {float3(1.0, 0.0, 0.0)};
#include "poligon/material.hlsli"

MaterialSurface Surface(SurfaceInput input) {
    MaterialSurface surface = DefaultSurface(input);
    surface.base_color = float3(0.0, 0.0, 0.0);
    surface.emission = material.paint;
    return surface;
}
