// The far forest's strips (poligon/world/far_forest.h): a picture of a forest's edge on upright
// strips, its coverage times the forest's density (the mesh's second texture coordinates, x),
// lit as ground facing up, fading in (dithered) with the distance from the rectangle of the
// patches that have plants. One of the engine's material shaders, built and embedded as the
// standard material is. Private to the engine.
#define MATERIAL_PATHS (MATERIAL_PATH_MESH | MATERIAL_PATH_INSTANCED)
#define MATERIAL_HAS_SURFACE
#define MATERIAL_HAS_PARAMETERS

struct MaterialParameters {
    float4 color;            // multiplies the picture
    float4 plants;           // the rectangle of the patches with plants: lowest x, z, highest x, z (world)
    float fade_width;        // meters over which strips fade in beyond it
    float has_plants;        // 1: the rectangle holds; 0: no patch has plants, nothing fades
};
static const MaterialParameters kMaterialDefaults = {float4(1.0, 1.0, 1.0, 1.0), float4(0.0, 0.0, 0.0, 0.0), 300.0, 0.0};

#include "poligon/material.hlsli"
#include "poligon/noise.hlsli"

POLIGON_MATERIAL_TEXTURE(Texture2D<float4>, strip)

MaterialSurface Surface(SurfaceInput input) {
    MaterialSurface surface = DefaultSurface(input);
    float4 texel = strip.Sample(strip_sampler, input.uv0);
    surface.base_color = texel.rgb * material.color.rgb;
    surface.alpha = texel.a * material.color.a * input.uv1.x;
    if (material.has_plants > 0.5) {
        float2 place = input.absolute_position.xz;
        float2 outside = max(max(material.plants.xy - place, place - material.plants.zw), 0.0);
        float fade = saturate(length(outside) / max(material.fade_width, 0.001));
        if (!KeptByFade(fade, input.pixel)) {
            surface.alpha = 0.0;
        }
    }
    // Lit as the canopy seen from afar: facing up on both sides of the strip.
    surface.geometric_normal = float3(0.0, 1.0, 0.0);
    surface.normal = surface.geometric_normal;
    surface.translucent = false;
    surface.metallic = 0.0;
    surface.roughness = 1.0;
    return surface;
}
