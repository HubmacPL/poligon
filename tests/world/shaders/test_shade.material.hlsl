// A material shader for material_values_test: its color is `tint`, and its Light gives the base
// color times `shade` (a value Surface hands to Light in MaterialCustom), so the shader's own
// values, a kind of plant's and an impostor's third picture can each be seen in the picture.
#define MATERIAL_PATHS (MATERIAL_PATH_MESH | MATERIAL_PATH_INSTANCED | MATERIAL_PATH_IMPOSTOR)
#define MATERIAL_HAS_SURFACE
#define MATERIAL_HAS_LIGHT
#define MATERIAL_HAS_PARAMETERS
#define MATERIAL_HAS_CUSTOM

struct MaterialParameters {
    float3 tint;
    float shade;
    int steps;   // an int, for PlantSettings' rounding
};
static const MaterialParameters kMaterialDefaults = {float3(1.0, 1.0, 1.0), 1.0, 0};

struct MaterialCustom {
    float shade;
};

#include "poligon/material.hlsli"

MaterialSurface Surface(SurfaceInput input) {
    MaterialSurface surface = DefaultSurface(input);
    surface.base_color = material.tint * (material.steps > 0 ? 0.5 : 1.0);
    surface.custom.shade = material.shade;
    return surface;
}

float3 Light(MaterialSurface surface, LightInput light, ShadingContext context) {
    return surface.base_color * surface.custom.shade;
}
