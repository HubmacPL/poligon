// A game's leaf material (examples/render/material_shader): leaves lit through from behind,
// with the shape of an older game's leaf shader (docs/en/shaders.md, Level 1). Written as a game
// writes one: switches, structs, the contract, textures, functions.
//
//   Vertex:  each vertex sways in the wind on three axes, by a curve of the wind's time and its
//            place, so a crown shimmers instead of moving as one.
//   Surface: the color texture times an occlusion map read with the second texture coordinates
//            (darker inside the crown); the normal map's alpha is the leaf's thickness, given as a
//            texture of its own (the asset list makes it with "channels a").
//   Light:   for the sun, where a leaf faces away from the camera and towards the sun, light
//            through the leaf (thinner: more, in the leaf's own warm color) takes the place of
//            the sun's ordinary light; two soft highlights. Point and spot lights, and the sky,
//            are the engine's.
#define MATERIAL_PATHS (MATERIAL_PATH_MESH | MATERIAL_PATH_INSTANCED | MATERIAL_PATH_IMPOSTOR)
#define MATERIAL_HAS_VERTEX
#define MATERIAL_HAS_SURFACE
#define MATERIAL_HAS_LIGHT
#define MATERIAL_HAS_PARAMETERS
#define MATERIAL_HAS_CUSTOM

struct MaterialParameters {
    float3 translucency_color;  // how much brighter, per color, light through a leaf is than the sun on it
    float sway;                 // meters of wind sway at full wind
    float3 sway_rates;          // how fast the curve runs along x, y and z
    float gloss;                // strength of the two highlights (0: none)
};
static const MaterialParameters kMaterialDefaults = {float3(1.6, 1.7, 1.1), 0.05, float3(0.15, 0.107, 0.192), 0.5};

struct MaterialCustom {
    float thickness;  // 0: thin, all the light through; 1: none
};

#include "poligon/material.hlsli"

POLIGON_MATERIAL_TEXTURE(Texture2D<float4>, base_color)
POLIGON_MATERIAL_TEXTURE(Texture2D<float4>, normal)
POLIGON_MATERIAL_TEXTURE(Texture2D<float>, thickness)
POLIGON_MATERIAL_TEXTURE(Texture2D<float>, crown_occlusion)

void Vertex(inout VertexState vertex, VertexContext context) {
    // A curve with flat ends that goes up and down once per unit: 32 (f (1 - f))^2 - 1, of the
    // fraction f of a phase that runs with time and with the vertex's place in the world.
    float3 place = context.origin + context.axis_x * vertex.object_position.x + context.axis_y * vertex.object_position.y +
                   context.axis_z * vertex.object_position.z;
    float phase = context.time + dot(place + context.noise_shift, float3(1.0, 1.0, 1.0));
    float3 f = frac(phase * material.sway_rates);
    float3 curve = 32.0 * (f * (1.0 - f)) * (f * (1.0 - f)) - 1.0;
    vertex.world_offset += curve * material.sway * context.wind.z;
}

MaterialSurface Surface(SurfaceInput input) {
    MaterialSurface surface = DefaultSurface(input);
    float4 texel = base_color.Sample(base_color_sampler, input.uv0);
    surface.base_color = texel.rgb * input.color.rgb * crown_occlusion.Sample(crown_occlusion_sampler, input.uv1);
    surface.alpha = texel.a * input.color.a;
    surface.normal = ApplyNormalMap(input, surface.geometric_normal, normal.Sample(normal_sampler, input.uv0).xy, input.uv0);
    surface.roughness = 0.7;
    surface.custom.thickness = thickness.Sample(thickness_sampler, input.uv0);
    return surface;
}

float3 Light(MaterialSurface surface, LightInput light, ShadingContext context) {
    float3 lit = DefaultLight(surface, light, context);
    if (light.kind != LIGHT_KIND_SUN) {
        return lit;
    }
    // How much the leaf stands between the camera and the sun: facing the sun with the side
    // the camera does not see.
    float facing = dot(surface.normal, light.to_light) * dot(surface.normal, -context.to_camera);
    float through = saturate(5.0 * facing - 0.5);
    float3 shine = (1.0 - surface.custom.thickness) * light.color * material.translucency_color * saturate(1.04 * light.shadow - 0.04);
    float3 sun = lerp(lit, shine * surface.base_color, through);
    // Two soft highlights: of the sun, and of the bright sky straight above.
    float3 towards_sun = normalize(context.to_camera + light.to_light);
    float3 towards_sky = normalize(context.to_camera + float3(0.0, 1.0, 0.0));
    float sun_highlight = pow(saturate(dot(towards_sun, surface.normal)), 32.0) * (0.09 * light.shadow + 0.01);
    float sky_highlight = pow(saturate(dot(towards_sky, surface.normal)), 32.0) * (0.4 * light.shadow + 0.6);
    return sun + material.gloss * light.color * (sun_highlight + sky_highlight * 0.06);
}
