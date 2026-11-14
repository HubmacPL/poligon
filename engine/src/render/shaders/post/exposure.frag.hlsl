// One pixel: the brightness multiplier tone mapping applies this frame, PostSettings::exposure
// times automatic exposure's (as tonemap.frag.hlsl works it out), for a game's render passes
// that read "exposure" (docs/en/shaders.md, Level 3). Written only in frames where one does.

[[vk::combinedImageSampler]][[vk::binding(0, 2)]]
Texture2D<float> luminance_texture : register(t0, space2);
[[vk::combinedImageSampler]][[vk::binding(0, 2)]]
SamplerState luminance_sampler : register(s0, space2);

cbuffer ExposureUniforms : register(b0, space3) {
    float4 parameters;     // x: exposure, w: automatic exposure on
    float4 auto_exposure;  // x: brightness the average is brought to, y: lowest multiplier, z: highest multiplier
};

struct FragmentInput {
    float4 clip_position : SV_Position;
    float2 uv : TEXCOORD0;
    float2 ndc : TEXCOORD1;
};

float main(FragmentInput input) : SV_Target0 {
    float exposure = parameters.x;
    if (parameters.w > 0.5) {
        float adapted = max(luminance_texture.Load(int3(0, 0, 0)), 0.0001);
        exposure *= clamp(auto_exposure.x / adapted, auto_exposure.y, auto_exposure.z);
    }
    return exposure;
}
