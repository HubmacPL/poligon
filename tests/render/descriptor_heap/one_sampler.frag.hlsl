// A material of one texture: moves the heap's index by one per draw.
[[vk::combinedImageSampler]][[vk::binding(0, 2)]]
Texture2D<float4> texture0 : register(t0, space2);
[[vk::combinedImageSampler]][[vk::binding(0, 2)]]
SamplerState sampler0 : register(s0, space2);

float4 main() : SV_Target {
    return texture0.SampleLevel(sampler0, float2(0.5, 0.5), 0.0);
}
