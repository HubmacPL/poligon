// Lays the clouds (clouds.frag.hlsl, drawn smaller) over the scene where it shows the sky:
// output rgb the clouds' light, a the share of the sky that still shows, blended as
// scene * a + rgb. The clouds' light is brought to the sky's brightness on screen
// (SkyExposureScale, Environment::sky_brightness).
#include "common.hlsli"

[[vk::combinedImageSampler]][[vk::binding(0, 2)]]
Texture2D<float4> cloud_texture : register(t0, space2);
[[vk::combinedImageSampler]][[vk::binding(0, 2)]]
SamplerState cloud_sampler : register(s0, space2);
[[vk::combinedImageSampler]][[vk::binding(1, 2)]]
Texture2D<float> depth_texture : register(t1, space2);
[[vk::combinedImageSampler]][[vk::binding(1, 2)]]
SamplerState depth_sampler : register(s1, space2);
// One pixel: the brightness automatic exposure is adapted to (white without it).
[[vk::combinedImageSampler]][[vk::binding(2, 2)]]
Texture2D<float> luminance_texture : register(t2, space2);
[[vk::combinedImageSampler]][[vk::binding(2, 2)]]
SamplerState luminance_sampler : register(s2, space2);

cbuffer CompositeUniforms : register(b0, space3) {
    float4 sky_exposure;  // see SkyExposureScale
};

struct FragmentInput {
    float4 clip_position : SV_Position;
    float2 uv : TEXCOORD0;
    float2 ndc : TEXCOORD1;
};

float4 main(FragmentInput input) : SV_Target0 {
    if (depth_texture.Load(int3(int2(input.clip_position.xy), 0)) > 0.0) {
        return float4(0.0, 0.0, 0.0, 1.0);  // land, trees, water: the clouds are behind them
    }
    float4 clouds = cloud_texture.SampleLevel(cloud_sampler, input.uv, 0.0);
    return float4(clouds.rgb * SkyExposureScale(sky_exposure, luminance_texture.Load(int3(0, 0, 0))), clouds.a);
}
