// A material shader for tests/render/material_shader_test.cpp: every function of the contract,
// with values a test can predict.
//   Vertex: moves the whole mesh by `offset` (meters, world space) plus `sway` times the time
//           along x, so shadows, depth and motion vectors of displaced geometry can be checked.
//   Surface: the texture `pattern` times `tint`; `glow` as emission; the draw data's `extra`
//           added to the color.
//   Light: with `flat_light` above 0, every light gives exactly flat_light times the base color
//          times its shadow (the default formula changed); otherwise the engine's.
#define MATERIAL_PATHS (MATERIAL_PATH_MESH | MATERIAL_PATH_SKINNED | MATERIAL_PATH_INSTANCED | MATERIAL_PATH_IMPOSTOR)
#define MATERIAL_HAS_VERTEX
#define MATERIAL_HAS_SURFACE
#define MATERIAL_HAS_LIGHT
#define MATERIAL_HAS_PARAMETERS
#define MATERIAL_HAS_DRAW_DATA
#define MATERIAL_HAS_VARYINGS
#define MATERIAL_BLEND_OPTIONAL

struct MaterialParameters {
    float3 tint;
    float flat_light;
    float3 offset;
    float sway;
    float3 glow;
    int mode;
};
static const MaterialParameters kMaterialDefaults = {float3(1.0, 1.0, 1.0), 0.0, float3(0.0, 0.0, 0.0), 0.0,
                                                     float3(0.0, 0.0, 0.0), 0};

struct MaterialDrawData {
    float4 extra;
};
static const MaterialDrawData kDrawDataDefaults = {float4(0.0, 0.0, 0.0, 0.0)};

struct MaterialVaryings {
    float lift;
};

#include "poligon/material.hlsli"

POLIGON_MATERIAL_TEXTURE(Texture2D<float4>, pattern)

void Vertex(inout VertexState vertex, VertexContext context) {
    vertex.world_offset += material.offset + float3(material.sway * context.time, 0.0, 0.0);
    vertex.varyings.lift = material.offset.y;
}

MaterialSurface Surface(SurfaceInput input) {
    MaterialSurface surface = DefaultSurface(input);
    float4 texel = pattern.Sample(pattern_sampler, input.uv0);
    surface.base_color = texel.rgb * material.tint * input.color.rgb + input.draw.extra.rgb;
    surface.alpha = texel.a * input.color.a;
    surface.emission = material.glow;
    return surface;
}

float3 Light(MaterialSurface surface, LightInput light, ShadingContext context) {
    if (material.flat_light > 0.0) {
        return surface.base_color * material.flat_light * light.shadow;
    }
    return DefaultLight(surface, light, context);
}
