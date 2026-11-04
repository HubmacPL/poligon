// A material shader for impostor_light_test: leaves lit only by a light through them that is
// sharply non-linear in the normal, as games' foliage often is (a share of the sun that grows
// quickly where the leaf stands between the camera and the sun), so that what an impostor hands
// Light can be compared with what the mesh's leaves get. `mode` picks what Light returns:
//   0: the light through, from the normal as given;
//   1: 1 where this Light runs (to count the pixels of these leaves: the engine's light lights
//      the plant's other parts);
//   2: the light through, from the normal shortened by the spread of the normals under the pixel
//      (on impostors, MaterialSurface::normal_variance; 0 on meshes, so meshes are as in mode 0);
//   3: the engine's light (DefaultLight), which adds light through thin leaves when the surface is
//      translucent: Surface leaves it not.
#define MATERIAL_PATHS (MATERIAL_PATH_MESH | MATERIAL_PATH_INSTANCED | MATERIAL_PATH_IMPOSTOR)
#define MATERIAL_HAS_SURFACE
#define MATERIAL_HAS_LIGHT
#define MATERIAL_HAS_PARAMETERS
#define MATERIAL_HAS_CUSTOM

struct MaterialParameters {
    int mode;
    float thinness;  // MaterialCustom's value: how much light passes, 0 to 1
};
static const MaterialParameters kMaterialDefaults = {0, 1.0};

struct MaterialCustom {
    float thinness;
};

#include "poligon/material.hlsli"

MaterialSurface Surface(SurfaceInput input) {
    MaterialSurface surface = DefaultSurface(input);
    surface.base_color = float3(1.0, 1.0, 1.0);
    surface.custom.thinness = material.thinness;
    return surface;
}

float3 Light(MaterialSurface surface, LightInput light, ShadingContext context) {
    if (material.mode == 1) {
        return float3(1.0, 1.0, 1.0);
    }
    if (material.mode == 3) {
        return DefaultLight(surface, light, context);
    }
    if (light.kind != LIGHT_KIND_SUN) {
        return float3(0.0, 0.0, 0.0);
    }
    float3 normal = surface.normal;
    if (material.mode == 2) {
        normal *= ImpostorNormalLength(surface);
    }
    float facing = dot(normal, light.to_light) * dot(normal, -context.to_camera);
    return saturate(5.0 * facing - 0.5) * surface.custom.thinness;
}
