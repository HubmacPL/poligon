// A game's ground material (examples/render/sun_light): the engine's surface and sun, and
// ambient light from two colors the game gives, the sky's from above and the ground's from
// below, as older games lit their terrain and grass, whatever the sky the engine draws.
// HemisphereAmbient (poligon/surface.hlsli) also darkens the sky's share where the sky
// occlusion map says hills and crowns hide the sky. The game changes the colors every frame
// with Renderer::SetMaterialShaderParameter. On the mesh, instanced (Vegetation, GroundCover)
// and terrain paths.
#define MATERIAL_PATHS (MATERIAL_PATH_MESH | MATERIAL_PATH_INSTANCED | MATERIAL_PATH_TERRAIN)
#define MATERIAL_HAS_AMBIENT
#define MATERIAL_HAS_PARAMETERS

struct MaterialParameters {
    float3 sky_color;     // ambient light from above
    float3 ground_color;  // ambient light from below
};
static const MaterialParameters kMaterialDefaults = {float3(0.22, 0.30, 0.32), float3(0.37, 0.36, 0.19)};

#include "poligon/material.hlsli"

float3 Ambient(MaterialSurface surface, ShadingContext context) {
    return HemisphereAmbient(surface, context, material.sky_color, material.ground_color);
}
