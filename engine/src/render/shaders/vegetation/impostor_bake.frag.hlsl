// Fragment shader used by Renderer::BakeImpostor: writes what a surface is, not how it is
// lit. Target 0: base color (sRGB-encoded) and coverage; target 1: the surface's facing in
// the model's own coordinates, as 0..1 per axis, and its ambient occlusion in alpha (read as
// in mesh.frag.hlsl). Cut-out pixels are dropped as in mesh.frag.hlsl.
#include "common.hlsli"

[[vk::combinedImageSampler]][[vk::binding(0, 2)]]
Texture2D<float4> base_texture : register(t0, space2);
[[vk::combinedImageSampler]][[vk::binding(0, 2)]]
SamplerState base_sampler : register(s0, space2);

[[vk::combinedImageSampler]][[vk::binding(1, 2)]]
Texture2D<float4> normal_texture : register(t1, space2);
[[vk::combinedImageSampler]][[vk::binding(1, 2)]]
SamplerState normal_sampler : register(s1, space2);

[[vk::combinedImageSampler]][[vk::binding(2, 2)]]
Texture2D<float4> orm_texture : register(t2, space2);
[[vk::combinedImageSampler]][[vk::binding(2, 2)]]
SamplerState orm_sampler : register(s2, space2);

[[vk::combinedImageSampler]][[vk::binding(3, 2)]]
Texture2D<float4> occlusion_texture : register(t3, space2);
[[vk::combinedImageSampler]][[vk::binding(3, 2)]]
SamplerState occlusion_sampler : register(s3, space2);

cbuffer MaterialUniforms : register(b0, space3) {
    float4 material_factors;  // z: alpha cutoff
    float4 material_flags;    // x: has normal map, y: has ORM texture, z: ORM red is occlusion
    float4 material_shading;  // y: has occlusion texture, z: it reads uv1
};

struct FragmentInput {
    float4 clip_position : SV_Position;
    float3 world_normal : TEXCOORD0;
    float4 color : TEXCOORD1;
    float2 uv : TEXCOORD2;
    float3 world_position : TEXCOORD3;
    float fade : TEXCOORD4;            // unused here; these keep the locations of mesh.vert.hlsl
    float4 motion_clip : TEXCOORD5;
    float4 previous_clip : TEXCOORD6;
    float2 uv1 : TEXCOORD7;
    bool is_front_face : SV_IsFrontFace;
};

struct FragmentOutput {
    float4 color : SV_Target0;
    float4 normal : SV_Target1;
};

FragmentOutput main(FragmentInput input) {
    float4 texel = base_texture.Sample(base_sampler, input.uv);
    float alpha = texel.a * input.color.a;
    if (material_factors.z > 0.0 && alpha < material_factors.z) {
        discard;
    }
    float3 normal = normalize(input.world_normal) * (input.is_front_face ? 1.0 : -1.0);
    if (material_flags.x > 0.5) {
        float2 map_xy = normal_texture.Sample(normal_sampler, input.uv).xy * 2.0 - 1.0;
        float3 map = float3(map_xy, sqrt(saturate(1.0 - dot(map_xy, map_xy))));
        normal = ApplyNormalMapSample(map, normal, input.world_position, input.uv);
    }
    float occlusion = 1.0;
    if (material_flags.y > 0.5 && material_flags.z > 0.5) {
        occlusion = orm_texture.Sample(orm_sampler, input.uv).r;
    }
    if (material_shading.y > 0.5) {
        float2 occlusion_uv = material_shading.z > 0.5 ? input.uv1 : input.uv;
        occlusion *= occlusion_texture.Sample(occlusion_sampler, occlusion_uv).r;
    }
    FragmentOutput output;
    output.color = float4(LinearToSrgb(saturate(texel.rgb * input.color.rgb)), 1.0);
    output.normal = float4(normal * 0.5 + 0.5, occlusion);
    return output;
}
