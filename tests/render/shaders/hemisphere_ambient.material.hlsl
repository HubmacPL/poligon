// A material shader for tests/render/sun_light_test.cpp: the engine's surface and light, and
// ambient light from two colors of its own (HemisphereAmbient), the sky's from above and the
// ground's from below, in place of the sky light map. A game changes the colors every frame
// with Renderer::SetMaterialShaderParameter.
#define MATERIAL_PATHS (MATERIAL_PATH_MESH | MATERIAL_PATH_INSTANCED | MATERIAL_PATH_TERRAIN)
#define MATERIAL_HAS_AMBIENT
#define MATERIAL_HAS_PARAMETERS

struct MaterialParameters {
    float3 sky_color;
    float3 ground_color;
};
static const MaterialParameters kMaterialDefaults = {float3(0.2, 0.3, 0.5), float3(0.3, 0.25, 0.1)};

#include "poligon/material.hlsli"

float3 Ambient(MaterialSurface surface, ShadingContext context) {
    return HemisphereAmbient(surface, context, material.sky_color, material.ground_color);
}
