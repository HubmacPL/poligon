// The engine's standard material (Material in poligon/render/renderer.h): the metallic-roughness
// model of glTF (base color, metallic, roughness, normal map, ambient occlusion, emission), cut
// out or blended, with the settings of plants: thin leaves lit through from behind, grass
// whose back faces keep the normal, normals turned up (normal_up), occlusion on direct light.
// Lit by the engine's own Light and Ambient. A material shader like a game's (docs/en/shaders.md).
#define MATERIAL_PATHS (MATERIAL_PATH_MESH | MATERIAL_PATH_SKINNED | MATERIAL_PATH_INSTANCED | MATERIAL_PATH_IMPOSTOR)
#define MATERIAL_HAS_SURFACE
#define MATERIAL_BLEND_OPTIONAL
#define MATERIAL_HAS_PARAMETERS

// Set from Material by the renderer (MakeStandardParameters in renderer/drawing.cpp).
struct MaterialParameters {
    float4 factors;   // x: metallic, y: roughness
    float4 flags;     // x: has normal map, y: has ORM texture, z: ORM red is occlusion, w: thin foliage (1; 2: back faces keep the normal)
    float4 shading;   // x: how far the normal turns towards straight up, y: has occlusion texture, z: it reads uv1, w: share of the occlusion on direct light
    float4 emissive;  // rgb: emitted light, w: 1 = multiplied by the emissive texture
};
static const MaterialParameters kMaterialDefaults = {float4(0.0, 0.8, 0.0, 0.0), float4(0.0, 0.0, 0.0, 0.0),
                                                     float4(0.0, 0.0, 0.0, 0.0), float4(0.0, 0.0, 0.0, 0.0)};

#include "poligon/material.hlsli"

// Color textures are stored sRGB-encoded; the texture format makes a sample linear.
POLIGON_MATERIAL_TEXTURE(Texture2D<float4>, base_color)
POLIGON_MATERIAL_TEXTURE(Texture2D<float4>, normal)
// Red: ambient occlusion, green: roughness, blue: metallic (the glTF layout).
POLIGON_MATERIAL_TEXTURE(Texture2D<float4>, orm)
// Emitted light, multiplied by Material::emissive (a color texture).
POLIGON_MATERIAL_TEXTURE(Texture2D<float4>, emissive)
// Ambient occlusion in its own image (Material::occlusion_texture), red channel.
POLIGON_MATERIAL_TEXTURE(Texture2D<float4>, occlusion)

MaterialSurface Surface(SurfaceInput input) {
    float4 texel = base_color.Sample(base_color_sampler, input.uv0);
    MaterialSurface surface;
    surface.alpha = texel.a * input.color.a;
    surface.base_color = texel.rgb * input.color.rgb;
    surface.metallic = material.factors.x;
    surface.roughness = material.factors.y;
    surface.occlusion = 1.0;
    if (material.flags.y > 0.5) {
        float3 orm_texel = orm.Sample(orm_sampler, input.uv0).rgb;
        surface.roughness *= orm_texel.g;
        surface.metallic *= orm_texel.b;
        if (material.flags.z > 0.5) {
            surface.occlusion = orm_texel.r;
        }
    }
    if (material.shading.y > 0.5) {
        float2 occlusion_uv = material.shading.z > 0.5 ? input.uv1 : input.uv0;
        surface.occlusion *= occlusion.Sample(occlusion_sampler, occlusion_uv).r;
    }
    surface.direct_occlusion = lerp(1.0, surface.occlusion, material.shading.w);

#ifdef POLIGON_BAKING
    // Impostor pictures keep the surface's own facing: the back of a leaf faces away.
    surface.geometric_normal = normalize(input.world_normal) * (input.is_front_face ? 1.0 : -1.0);
#else
    // The back side of a double-sided surface is lit as if its normal pointed the other way,
    // unless the material keeps it (grass blades with normals pointing up).
    bool flip_normal = !input.is_front_face && material.flags.w < 1.5;
    surface.geometric_normal = normalize(input.world_normal) * (flip_normal ? -1.0 : 1.0);
    if (material.shading.x > 0.0) {
        // Grass and low plants: lit like the ground they stand on.
        surface.geometric_normal =
            normalize(lerp(surface.geometric_normal, float3(0.0, 1.0, 0.0), material.shading.x) + float3(0.0, 1e-4, 0.0));
    }
#endif
    surface.normal = surface.geometric_normal;
    if (material.flags.x > 0.5) {
        surface.normal = ApplyNormalMap(input, surface.geometric_normal, normal.Sample(normal_sampler, input.uv0).xy, input.uv0);
    }
    surface.translucent = material.flags.w > 0.5;
    surface.emission = material.emissive.rgb;
    if (material.emissive.w > 0.5) {
        surface.emission *= emissive.Sample(emissive_sampler, input.uv0).rgb;
    }
    surface.normal_variance = 0.0;
    surface.custom = (MaterialCustom)0;
    return surface;
}
