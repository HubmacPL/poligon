// Shared by the impostor shaders. An impostor is a flat card that shows pictures of a model
// taken from many directions (Renderer::BakeImpostor); it stands in for the model far away.
//
// The pictures are taken from frames_per_side x frames_per_side directions spread over the
// half sphere above the model ("hemi-octahedral" layout): grid point g (each coordinate -1
// at the first frame, 1 at the last) maps to a direction, the middle of the grid looks
// straight down, the edge of the grid looks from the horizon. renderer.cpp holds the same
// two functions for baking; they must agree.
#include "poligon/geometry.hlsli"  // FacingAxes

// Grid point (-1..1, -1..1) to the direction from the model's middle towards the camera.
float3 HemiOctahedronDirection(float2 grid) {
    float3 direction = float3((grid.x - grid.y) * 0.5, 0.0, (grid.x + grid.y) * 0.5);
    direction.y = 1.0 - abs(direction.x) - abs(direction.z);
    return normalize(direction);
}

// The inverse: a direction (below the horizon counts as on it) to its grid point.
float2 HemiOctahedronGrid(float3 direction) {
    direction.y = max(direction.y, 0.0);
    direction /= abs(direction.x) + abs(direction.y) + abs(direction.z);
    return float2(direction.x + direction.z, direction.z - direction.x);
}

#ifdef IMPOSTOR_FRAGMENT
// The atlases, for fragment shaders. A fragment shader that defines IMPOSTOR_FRAGMENT (and
// IMPOSTOR_NORMALS when it needs the normals) before including this file gets them as
// textures 0 and 1, or at the slots IMPOSTOR_COLOR_BINDING/_T/_S and IMPOSTOR_NORMAL_BINDING/_T/_S
// it defines (a material's impostors: 14 and 15). They are globals because textures passed to
// functions as arguments do not compile to SPIR-V.
#ifndef IMPOSTOR_COLOR_BINDING
#define IMPOSTOR_COLOR_BINDING 0
#define IMPOSTOR_COLOR_T t0
#define IMPOSTOR_COLOR_S s0
#define IMPOSTOR_NORMAL_BINDING 1
#define IMPOSTOR_NORMAL_T t1
#define IMPOSTOR_NORMAL_S s1
#endif
[[vk::combinedImageSampler]][[vk::binding(IMPOSTOR_COLOR_BINDING, 2)]]
Texture2D<float4> impostor_color_atlas : register(IMPOSTOR_COLOR_T, space2);
[[vk::combinedImageSampler]][[vk::binding(IMPOSTOR_COLOR_BINDING, 2)]]
SamplerState impostor_color_sampler : register(IMPOSTOR_COLOR_S, space2);
#ifdef IMPOSTOR_NORMALS
[[vk::combinedImageSampler]][[vk::binding(IMPOSTOR_NORMAL_BINDING, 2)]]
Texture2D<float4> impostor_normal_atlas : register(IMPOSTOR_NORMAL_T, space2);
[[vk::combinedImageSampler]][[vk::binding(IMPOSTOR_NORMAL_BINDING, 2)]]
SamplerState impostor_normal_sampler : register(IMPOSTOR_NORMAL_S, space2);
#endif
#ifdef IMPOSTOR_CUSTOM
// The material's MaterialCustom (a third picture, black for an impostor baked without one), at
// IMPOSTOR_CUSTOM_BINDING/_T/_S.
[[vk::combinedImageSampler]][[vk::binding(IMPOSTOR_CUSTOM_BINDING, 2)]]
Texture2D<float4> impostor_custom_atlas : register(IMPOSTOR_CUSTOM_T, space2);
[[vk::combinedImageSampler]][[vk::binding(IMPOSTOR_CUSTOM_BINDING, 2)]]
SamplerState impostor_custom_sampler : register(IMPOSTOR_CUSTOM_S, space2);
#endif

struct ImpostorTexel {
    float4 color;   // rgb: base color (linear), a: coverage
    float3 normal;  // in the model's own coordinates (zero without IMPOSTOR_NORMALS)
    float occlusion;  // ambient occlusion from the normal picture's alpha (1 without IMPOSTOR_NORMALS)
    float4 custom;    // the material's packed MaterialCustom (zero without IMPOSTOR_CUSTOM)
};

// Blends one pixel from four neighboring frames. `atlas_uv` holds each frame's position in
// the atlas, `frame_uv` the position within the frame (outside 0..1 there is nothing:
// the point lies beyond that picture's edge), `blend` the weights along x and y.
ImpostorTexel SampleImpostor(float2 atlas_uv[4], float2 frame_uv[4], float2 blend) {
    float weights[4] = {(1.0 - blend.x) * (1.0 - blend.y), blend.x * (1.0 - blend.y), (1.0 - blend.x) * blend.y,
                        blend.x * blend.y};
    float3 color = float3(0.0, 0.0, 0.0);
    float3 normal = float3(0.0, 0.0, 0.0);
    float occlusion = 0.0;
    float4 custom = float4(0.0, 0.0, 0.0, 0.0);
    float coverage = 0.0;
    [unroll] for (int i = 0; i < 4; ++i) {
        bool inside = all(frame_uv[i] >= 0.0) && all(frame_uv[i] <= 1.0);
        float4 texel = impostor_color_atlas.Sample(impostor_color_sampler, atlas_uv[i]);
        float weight = inside ? weights[i] * texel.a : 0.0;
        color += texel.rgb * weight;
        coverage += weight;
#ifdef IMPOSTOR_NORMALS
        float4 normal_texel = impostor_normal_atlas.Sample(impostor_normal_sampler, atlas_uv[i]);
        normal += (normal_texel.xyz * 2.0 - 1.0) * weight;
        occlusion += normal_texel.a * weight;
#else
        occlusion += weight;
#endif
#ifdef IMPOSTOR_CUSTOM
        custom += impostor_custom_atlas.Sample(impostor_custom_sampler, atlas_uv[i]) * weight;
#endif
    }
    ImpostorTexel result;
    result.color = float4(color / max(coverage, 0.0001), coverage);
    result.normal = normal;
    result.occlusion = occlusion / max(coverage, 0.0001);
    result.custom = custom / max(coverage, 0.0001);
    return result;
}
#endif
