// Fragment shader of the terrain in the shadow pass (materials have their own, entry_depth_only.hlsli). Only depth is written; the
// shader exists so that cut-out materials (leaves) cast shadows of their visible shape, not
// of their whole square, and so that plants fading between levels of detail do so here too.
#include "common.hlsli"

[[vk::combinedImageSampler]][[vk::binding(0, 2)]]
Texture2D<float4> base_texture : register(t0, space2);
[[vk::combinedImageSampler]][[vk::binding(0, 2)]]
SamplerState base_sampler : register(s0, space2);

// Uniform buffer 1, as a material's (poligon_internal/material_bindings.hlsli): buffer 0 is the
// frame's in these passes. x: alpha cutoff, w: the frame's noise offset.
cbuffer MaterialUniforms : register(b1, space3) {
    float4 material_engine;
};

struct FragmentInput {
    float4 clip_position : SV_Position;
    float3 world_normal : TEXCOORD0;
    float4 color : TEXCOORD1;
    float2 uv : TEXCOORD2;
    float3 world_position : TEXCOORD3;
    float fade : TEXCOORD4;  // see KeptByFade in common.hlsli
};

void main(FragmentInput input) {
    if (!KeptByFade(input.fade, input.clip_position.xy + float2(material_engine.w, 0.0))) {
        discard;
    }
    if (material_engine.x > 0.0) {
        float alpha = base_texture.Sample(base_sampler, input.uv).a * input.color.a;
        if (alpha < material_engine.x) {
            discard;
        }
    }
}
